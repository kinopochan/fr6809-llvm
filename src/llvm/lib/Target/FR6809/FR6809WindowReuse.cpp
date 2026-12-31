//===-- FR6809WindowReuse.cpp - Reuse the open far window ------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// doremi-kintex (mmrport): every access through a pointer is self-contained --
// it writes the pointer to the MMR's address port, maps pages 13/14 and reads
// back the window address (7 instructions) before the one that does the work.
// `p->a; p->b; p->c` therefore opens the same window three times (2026-12-19,
// DOOM's P_MobjThinker: six times in a row).
//
// This pass runs last, after register allocation and block placement. It keeps
// a value number for every 16-bit DP word and for D, describes a pointer as
// root + constant offset (copies, `p + imm` and `&global + off` share a root),
// and remembers which pointer the window was opened with. An access that is
// 0..4080 bytes above it is rewritten:
//   PN*  X still holds the window address:       `ldd off,x`
//   PM*  X was used for something else, but the port still holds it:
//                                                `ldx $FF84 / ldd off,x`
// (the window is two consecutive pages, the same limit as SelectPtrOff.)
//
// An access to a constant address in this CPU's own BRAM ($0FFF2000-$0FFF2FFF,
// always visible as logical page 0) needs no window at all: ND*.
//
// State flows into a block where all its predecessors agree. Into a loop header
// only constants flow (immediates, &global + off: the same value on every trip;
// found with a small fixed point before anything is rewritten). Stack slots are
// followed too, so a constant address that was spilled before a loop is still
// known inside it (not in functions that take the address of a local). Calls,
// inline asm and everything that defines WIN end the window. A pointer constant or `p + imm`
// that only fed rewritten accesses is deleted when nothing reads it.
//
// Constant addresses share one root, so an access to the MMR or to its address
// port by physical address ($0FFF1F20.., $0FFF1F80..) is seen and closes the
// window (sw/mmrport).
//
//===----------------------------------------------------------------------===//

#include "FR6809.h"
#include "FR6809InstrInfo.h"
#include "FR6809Subtarget.h"
#include "llvm/ADT/PostOrderIterator.h"
#include "llvm/ADT/DenseSet.h"
#include "llvm/CodeGen/LiveRegUnits.h"
#include "llvm/CodeGen/MachineFunctionPass.h"
#include "llvm/CodeGen/MachineInstrBuilder.h"
#include "llvm/Support/CommandLine.h"
#include <map>

using namespace llvm;

static cl::opt<bool> EnableWindowReuse("fr6809-window-reuse", cl::init(true), cl::Hidden,
                                       cl::desc("Reuse the open far window (mmrport)"));

namespace {
constexpr int NWords = 32;   // R0..R31; D is index NWords

struct Ptr {                 // root + offset
  unsigned Root = 0;
  int64_t Off = 0;
  bool operator==(const Ptr &O) const { return Root == O.Root && Off == O.Off; }
};

struct State {
  unsigned VN[NWords + 1] = {};   // 0 = unknown
  std::map<int, unsigned> Slots;  // stack words, by address relative to S at function entry
  int Sp = 0;                     // S, relative to function entry
  Ptr Win;                        // what the window was opened with (Root 0 = closed)
  bool XValid = false;            // X = the window address of Win
  bool operator==(const State &O) const {
    return std::equal(VN, VN + NWords + 1, O.VN) && Slots == O.Slots && Sp == O.Sp && Win == O.Win && XValid == O.XValid;
  }
};

class FR6809WindowReuse : public MachineFunctionPass {
public:
  static char ID;
  FR6809WindowReuse() : MachineFunctionPass(ID) {}
  StringRef getPassName() const override { return "FR6809 far window reuse"; }
  bool runOnMachineFunction(MachineFunction &MF) override;

private:
  const TargetInstrInfo *TII = nullptr;
  const TargetRegisterInfo *TRI = nullptr;
  unsigned NextVN = 1;
  DenseMap<std::pair<unsigned, unsigned>, Ptr> Desc;               // (hi, lo) value pair -> root + offset
  DenseMap<std::pair<const void *, unsigned>, unsigned> SymRoot;   // symbol -> root
  std::map<std::pair<unsigned, int64_t>, std::pair<unsigned, unsigned>> SymPair; // root + offset -> its value pair
  DenseMap<unsigned, unsigned> ImmVN, VNImm;                       // 16-bit constant <-> its value number
  DenseSet<unsigned> Const;                                        // value numbers and roots that are constants
  unsigned AbsRoot = 0;                                            // root of the constant addresses
  bool UseSlots = false, Rewrite = false;
  MCPhysReg Word[NWords + 1];
  SmallPtrSet<MachineInstr *, 32> Maybe;                           // constant address makers, deletable when dead

  unsigned fresh(unsigned &V) { return V ? V : (V = NextVN++); }
  unsigned vn(State &S, int I) { return fresh(S.VN[I]); }
  unsigned immVN(unsigned C) {
    unsigned &N = ImmVN[C];
    if (!N) { N = NextVN++; VNImm[N] = C; Const.insert(N); }
    return N;
  }
  int wordIndex(Register R) const {
    for (int I = 0; I <= NWords; ++I)
      if (Word[I] == R) return I;
    return -1;
  }
  int hiWord(Register P) const { return wordIndex(TRI->getSubReg(P, sub_word_hi)); }
  int loWord(Register P) const { return wordIndex(TRI->getSubReg(P, sub_word_lo)); }
  Ptr describe(State &S, Register P) {
    int H = hiWord(P), L = loWord(P);
    if (H < 0 || L < 0) return Ptr();
    unsigned VH = vn(S, H), VL = vn(S, L);
    auto &D = Desc[{VH, VL}];
    if (!D.Root) {
      auto IH = VNImm.find(VH), IL = VNImm.find(VL);
      if (IH != VNImm.end() && IL != VNImm.end()) {
        D.Root = AbsRoot;
        D.Off = (int64_t)IH->second << 16 | IL->second;
      } else
        D.Root = NextVN++;
    }
    return D;
  }
  bool define(State &S, Register P, Ptr V) {                       // P = V (after the clobbers); true = a constant
    int H = hiWord(P), L = loWord(P);
    if (H < 0 || L < 0 || !V.Root) return false;
    if (V.Root == AbsRoot) {
      S.VN[H] = immVN(V.Off >> 16 & 0xFFFF);
      S.VN[L] = immVN(V.Off & 0xFFFF);
      return true;
    }
    if (Const.count(V.Root)) {
      auto &SP = SymPair[{V.Root, V.Off}];
      if (!SP.first) { SP = {NextVN, NextVN + 1}; NextVN += 2; Const.insert(SP.first); Const.insert(SP.second); }
      S.VN[H] = SP.first;
      S.VN[L] = SP.second;
      Desc[{SP.first, SP.second}] = V;
      return true;
    }
    Desc[{vn(S, H), vn(S, L)}] = V;
    return false;
  }
  void clobberReg(State &S, Register R) {
    for (int I = 0; I <= NWords; ++I)
      if (TRI->regsOverlap(Word[I], R)) S.VN[I] = 0;
  }
  void clobber(State &S, const MachineInstr &MI) {
    for (int I = 0; I <= NWords; ++I)
      if (S.VN[I] && MI.modifiesRegister(Word[I], TRI)) S.VN[I] = 0;
    if (MI.modifiesRegister(FR6809::X, TRI)) S.XValid = false;
    if (MI.modifiesRegister(FR6809::WIN, TRI) || MI.isCall() || MI.isInlineAsm()) {
      S.Win = Ptr();
      S.XValid = false;
    }
  }
  static bool onStack(const MachineInstr &MI, unsigned Op) {       // (base S, constant offset)
    return MI.getOperand(Op).isReg() && MI.getOperand(Op).getReg() == FR6809::S && MI.getOperand(Op + 1).isImm();
  }
  void visit(MachineBasicBlock &MBB, State &S);
  State entryState(MachineBasicBlock *MBB, DenseMap<const MachineBasicBlock *, State> &Out,
                   const DenseMap<const MachineBasicBlock *, unsigned> &Order, bool EmptyHeaders);
  bool dropDead(MachineBasicBlock &MBB);
  bool Changed = false;
};
} // namespace

char FR6809WindowReuse::ID = 0;

namespace {
struct Access { unsigned PN, PM, ND; int AddrOp, OffOp; bool SetsX; };
}
static bool getAccess(unsigned Opc, Access &A) {
  switch (Opc) {
#define K0(Old, New, Addr) case FR6809::Old: A = {FR6809::PN##New, FR6809::PM##New, FR6809::ND##New, Addr, -1, false}; return true;
#define K1(New, Addr) case FR6809::PK##New: A = {FR6809::PN##New, FR6809::PM##New, FR6809::ND##New, Addr, Addr + 1, true}; return true;
    K0(PTRLD16K, LD16, 1) K0(PTRLD8K, LD8, 1) K0(PTRLD8ZXK, LD8ZX, 1) K0(PTRLD8SXK, LD8SX, 1)
    K0(PTRST16K, ST16, 0) K0(PTRST8K, ST8, 0)
    K1(LD16, 1) K1(LD8, 1) K1(LD8ZX, 1) K1(LD8SX, 1) K1(LD32, 1)
    K1(ST16, 0) K1(ST8, 0) K1(ST32, 0) K1(LD64, 1) K1(ST64, 0)
#undef K0
#undef K1
  default: return false;
  }
}

void FR6809WindowReuse::visit(MachineBasicBlock &MBB, State &S) {
  for (MachineInstr &MI : make_early_inc_range(MBB)) {
    if (MI.isDebugInstr()) continue;
    Access A;
    if (getAccess(MI.getOpcode(), A)) {
      Ptr P = describe(S, MI.getOperand(A.AddrOp).getReg());
      int64_t Off = A.OffOp >= 0 ? MI.getOperand(A.OffOp).getImm() : 0, Addr = P.Off + Off, NewOff = 0;
      unsigned NewOpc = 0;
      if (P.Root == AbsRoot && Addr >= 0x0FFF2000 && Addr <= 0x0FFF2FF8) {   // this CPU's own BRAM
        NewOpc = A.ND;
        NewOff = Addr & 0xFFF;
      } else if (P.Root && S.Win.Root == P.Root && P.Off >= S.Win.Off && Addr - S.Win.Off <= 4080) {
        NewOpc = S.XValid ? A.PN : A.PM;
        NewOff = Addr - S.Win.Off;
        S.XValid = true;
      } else {
        S.Win = P;
        S.XValid = A.SetsX;
      }
      // what it loads is also in D
      S.VN[NWords] = 0;
      if (A.AddrOp == 1) {
        Register Dst = MI.getOperand(0).getReg();
        clobberReg(S, Dst);
        int L = FR6809::GR16RegClass.contains(Dst) ? wordIndex(Dst) : FR6809::GR32RegClass.contains(Dst) ? loWord(Dst) : -1;
        if (L >= 0) S.VN[NWords] = vn(S, L);
      }
      // The MMR ($FF20-$FF3F) and its address port ($FF80-$FF87) through their physical address.
      if (P.Root == AbsRoot && Addr >> 12 == 0x0FFF1) {
        unsigned R = Addr & 0xFFF;
        if ((R >= 0xF1D && R < 0xF40) || (R >= 0xF7D && R < 0xF88)) S.Win = Ptr();
      }
      if (NewOpc && Rewrite) {
        auto MIB = BuildMI(MBB, MI, MI.getDebugLoc(), TII->get(NewOpc));
        for (int I = 0, E = MI.getNumExplicitOperands(); I != E; ++I) {
          if (I == A.AddrOp) MIB.addImm(NewOff);
          else if (I != A.OffOp) MIB.add(MI.getOperand(I));
        }
        MI.eraseFromParent();
        Changed = true;
      }
      continue;
    }
    switch (MI.getOpcode()) {
    case FR6809::LDDdp: {
      int I = wordIndex(MI.getOperand(0).getReg());
      unsigned V = I >= 0 ? vn(S, I) : 0;
      if (Rewrite && V && S.VN[NWords] == V) {                     // D has it already; the std sets the same flags
        auto Next = skipDebugInstructionsForward(std::next(MachineBasicBlock::iterator(MI)), MBB.end());
        if (Next != MBB.end() && Next->getOpcode() == FR6809::STDdp) {
          MI.eraseFromParent();
          Changed = true;
          continue;
        }
      }
      clobber(S, MI);
      S.VN[NWords] = V;
      continue;
    }
    case FR6809::STDdp: {
      unsigned V = vn(S, NWords);
      int I = wordIndex(MI.getOperand(0).getReg());
      clobber(S, MI);
      if (I >= 0) S.VN[I] = V;
      if (Const.count(V)) Maybe.insert(&MI);
      continue;
    }
    case FR6809::SETimm16: {
      int I = wordIndex(MI.getOperand(0).getReg());
      unsigned V = MI.getOperand(1).isImm() ? immVN(MI.getOperand(1).getImm() & 0xFFFF) : 0;
      clobber(S, MI);
      if (I >= 0) S.VN[I] = V;
      S.VN[NWords] = V;
      Maybe.insert(&MI);
      continue;
    }
    case FR6809::SETptrPhys: {
      const MachineOperand &Sym = MI.getOperand(1);
      Ptr V;
      if (Sym.isGlobal() || Sym.isSymbol()) {
        const void *Key = Sym.isGlobal() ? (const void *)Sym.getGlobal() : (const void *)Sym.getSymbolName();
        unsigned &R = SymRoot[{Key, Sym.getTargetFlags()}];
        if (!R) { R = NextVN++; Const.insert(R); }
        V.Root = R;
        V.Off = Sym.getOffset();
      }
      clobber(S, MI);
      define(S, MI.getOperand(0).getReg(), V);
      Maybe.insert(&MI);
      continue;
    }
    case FR6809::ADDvm32i: {
      Ptr V = describe(S, MI.getOperand(1).getReg());
      uint32_t C = (uint32_t)(MI.getOperand(2).getImm() & 0xFFFF) | (uint32_t)(MI.getOperand(3).getImm() & 0xFF) << 16 |
                   (uint32_t)(MI.getOperand(4).getImm() & 0xFF) << 24;
      V.Off += (int32_t)C;
      if (V.Root == AbsRoot) V.Off &= 0xFFFFFFFF;
      clobber(S, MI);
      define(S, MI.getOperand(0).getReg(), V);
      Maybe.insert(&MI);
      continue;
    }
    case FR6809::MOV16rm:
      if (UseSlots && onStack(MI, 1)) {
        unsigned V = fresh(S.Slots[S.Sp + MI.getOperand(2).getImm()]);
        int I = wordIndex(MI.getOperand(0).getReg());
        clobber(S, MI);
        if (I >= 0) S.VN[I] = V;
        S.VN[NWords] = V;
        if (Const.count(V)) Maybe.insert(&MI);
        continue;
      }
      break;
    case FR6809::MOV16mr:
      if (UseSlots && onStack(MI, 0)) {
        int I = wordIndex(MI.getOperand(2).getReg()), At = S.Sp + MI.getOperand(1).getImm();
        unsigned V = I >= 0 ? vn(S, I) : 0;
        S.Slots.erase(At - 1);
        S.Slots.erase(At + 1);
        S.Slots[At] = V;
        clobber(S, MI);
        S.VN[NWords] = V;
        continue;
      }
      break;
    case FR6809::MOV8mr:
      if (UseSlots && onStack(MI, 0)) {
        int At = S.Sp + MI.getOperand(1).getImm();
        S.Slots.erase(At - 1);
        S.Slots.erase(At);
        clobber(S, MI);
        continue;
      }
      break;
    case FR6809::MOV8rm:
    case FR6809::ZEXrm16:
      clobber(S, MI);
      continue;
    case FR6809::PSHScc:
      S.Sp -= 1;
      clobber(S, MI);
      continue;
    case FR6809::PULScc:
      S.Sp += 1;
      clobber(S, MI);
      continue;
    case FR6809::LEASi: {
      int64_t N = 0;
      for (const MachineOperand &MO : MI.explicit_operands())
        if (MO.isImm()) N = MO.getImm();
      S.Sp += N;
      S.Slots.erase(S.Slots.begin(), S.Slots.lower_bound(S.Sp));   // freed: anything may overwrite it
      clobber(S, MI);
      continue;
    }
    default:
      break;
    }
    // Anything else that names S might write the frame. (A call only writes below S and its own arguments.)
    if (!MI.isCall())
      for (const MachineOperand &MO : MI.operands())
        if (MO.isReg() && MO.getReg() == FR6809::S && (!MO.isImplicit() || MO.isDef())) { S.Slots.clear(); break; }
    if (MI.isInlineAsm()) S.Slots.clear();
    clobber(S, MI);
  }
}

State FR6809WindowReuse::entryState(MachineBasicBlock *MBB, DenseMap<const MachineBasicBlock *, State> &Out,
                                    const DenseMap<const MachineBasicBlock *, unsigned> &Order, bool EmptyHeaders) {
  State S;
  if (MBB->pred_empty() || MBB->hasAddressTaken()) return S;
  bool Header = false, First = true;
  for (MachineBasicBlock *P : MBB->predecessors()) {
    auto OP = Order.find(P);
    if (OP == Order.end()) continue;                               // unreachable
    if (OP->second >= Order.lookup(MBB)) Header = true;
    auto It = Out.find(P);
    if (It == Out.end()) continue;                                 // not visited yet: assume it agrees
    const State &O = It->second;
    if (First) { S = O; First = false; continue; }
    for (int I = 0; I <= NWords; ++I)
      if (S.VN[I] != O.VN[I]) S.VN[I] = 0;
    if (S.Sp != O.Sp) { S.Slots.clear(); S.Sp = O.Sp; UseSlots = false; }
    for (auto I = S.Slots.begin(); I != S.Slots.end();) {
      auto J = O.Slots.find(I->first);
      I = J == O.Slots.end() || J->second != I->second ? S.Slots.erase(I) : std::next(I);
    }
    if (!(S.Win == O.Win)) S.Win = Ptr();
    S.XValid &= O.XValid;
  }
  if (Header) {
    int Sp = S.Sp;
    if (EmptyHeaders) { S = State(); S.Sp = Sp; return S; }
    for (unsigned &V : S.VN)
      if (!Const.count(V)) V = 0;
    for (auto I = S.Slots.begin(); I != S.Slots.end();)
      I = Const.count(I->second) ? std::next(I) : S.Slots.erase(I);
    if (!Const.count(S.Win.Root)) S.Win = Ptr();
  }
  if (!S.Win.Root) S.XValid = false;
  return S;
}

// Delete the address computations that nothing reads any more.
bool FR6809WindowReuse::dropDead(MachineBasicBlock &MBB) {
  bool Any = false;
  LiveRegUnits Live(*TRI);
  Live.addLiveOuts(MBB);
  for (MachineInstr &MI : make_early_inc_range(reverse(MBB))) {
    if (MI.isDebugInstr()) continue;
    if (Maybe.count(&MI) && Live.available(MI.getOperand(0).getReg()) && Live.available(FR6809::CC) &&
        Live.available(FR6809::D)) {
      Maybe.erase(&MI);
      MI.eraseFromParent();
      Any = true;
      continue;
    }
    if (MI.getOpcode() == FR6809::LDDdp && Live.available(FR6809::D) && Live.available(FR6809::CC)) {
      MI.eraseFromParent();                                        // its std went away
      Any = true;
      continue;
    }
    Live.stepBackward(MI);
  }
  return Any;
}

bool FR6809WindowReuse::runOnMachineFunction(MachineFunction &MF) {
  const auto &ST = MF.getSubtarget<FR6809Subtarget>();
  if (!EnableWindowReuse || !ST.hasMMRPort() || MF.getFunction().hasOptNone()) return false;
  TII = ST.getInstrInfo();
  TRI = ST.getRegisterInfo();
  for (MCPhysReg R : FR6809::GR16RegClass) {
    unsigned E = TRI->getEncodingValue(R);
    assert(E / 2 < NWords && "unexpected GR16 register");
    Word[E / 2] = R;
  }
  Word[NWords] = FR6809::D;
  NextVN = 1;
  Desc.clear();
  SymRoot.clear();
  SymPair.clear();
  ImmVN.clear();
  VNImm.clear();
  Const.clear();
  Maybe.clear();
  AbsRoot = NextVN++;
  Const.insert(AbsRoot);
  Changed = false;

  UseSlots = true;                 // unless something can write the frame behind our back
  for (MachineBasicBlock &MBB : MF)
    for (MachineInstr &MI : MBB)
      switch (MI.getOpcode()) {
      case FR6809::LEAframe: case FR6809::LEAframeU: case FR6809::ADDframe: case FR6809::ALLOCA: case FR6809::DPtoS:
      case FR6809::TFRSU: case FR6809::TFRUS: case FR6809::PSHSu: case FR6809::PULSu:
        UseSlots = false;
        break;
      default:
        if (MI.isInlineAsm()) UseSlots = false;
      }

  ReversePostOrderTraversal<MachineFunction *> RPOT(&MF);
  DenseMap<const MachineBasicBlock *, unsigned> Order;
  unsigned N = 0;
  for (MachineBasicBlock *MBB : RPOT) Order[MBB] = N++;

  // Find the states first (what flows around a loop only shrinks), then rewrite with them.
  DenseMap<const MachineBasicBlock *, State> In, Out;
  bool Stable = false;
  Rewrite = false;
  for (int Round = 0; Round < 10 && !Stable; ++Round) {
    Stable = true;
    for (MachineBasicBlock *MBB : RPOT) {
      State S = entryState(MBB, Out, Order, false);
      bool Header = any_of(MBB->predecessors(), [&](MachineBasicBlock *P) {
        auto It = Order.find(P);
        return It != Order.end() && It->second >= Order.lookup(MBB);
      });
      if (Header) {
        auto It = In.find(MBB);
        if (It == In.end() || !(It->second == S)) { Stable = false; In[MBB] = S; }
      }
      visit(*MBB, S);
      Out[MBB] = S;
    }
  }
  Maybe.clear();
  if (!Stable) Out.clear();
  Rewrite = true;
  for (MachineBasicBlock *MBB : RPOT) {
    State S = entryState(MBB, Out, Order, !Stable);
    visit(*MBB, S);
    Out[MBB] = S;
  }
  if (Changed && MF.getRegInfo().tracksLiveness())
    for (MachineBasicBlock &MBB : MF)
      while (dropDead(MBB)) {}
  return Changed;
}

FunctionPass *llvm::createFR6809WindowReusePass() { return new FR6809WindowReuse(); }
