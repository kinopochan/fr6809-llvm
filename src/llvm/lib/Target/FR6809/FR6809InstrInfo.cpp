//===-- FR6809InstrInfo.cpp - FR6809 Instruction Information --------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This file contains the FR6809 implementation of the TargetInstrInfo class.
//
//===----------------------------------------------------------------------===//

#include "FR6809InstrInfo.h"
#include "FR6809.h"
#include "FR6809Subtarget.h"
#include "llvm/CodeGen/MachineFrameInfo.h"
#include "llvm/CodeGen/MachineInstrBuilder.h"
#include "llvm/Support/ErrorHandling.h"
#include "llvm/Support/raw_ostream.h"

using namespace llvm;

#define GET_INSTRINFO_CTOR_DTOR
#include "FR6809GenInstrInfo.inc"

// Pin the vtable to this file.
void FR6809InstrInfo::anchor() {}

FR6809InstrInfo::FR6809InstrInfo(const FR6809Subtarget &STI)
    : FR6809GenInstrInfo(STI, RI, FR6809::ADJCALLSTACKDOWN,
                         FR6809::ADJCALLSTACKUP),
      RI() {}

// A spill / reload (ldd/std n,s ...) clobbers CC, like a register copy. If CC is
// still live where the register allocator puts it -- between a compare and its
// conditional branch -- it has to be bracketed with pshs cc / puls cc (as
// copyPhysReg does). Found 2026-11-22: a reload of a u32 landed between
// `cmpd #0` and `lbne` (sw/pcm, doremi-kintex).
// The bracket itself goes in later, in eliminateFrameIndex: the allocator takes
// the LAST instruction a folded spill / reload emits for the memory access, so
// emitting three here put the live range of the register at the `puls cc`
// (2026-12-19: crash in the spill hoister on DOOM's R_InitTextures). Here the
// instruction only loses its CC def, which is what marks it for the bracket.
static void keepCCForSlot(const TargetRegisterInfo &TRI, MachineBasicBlock &MBB,
                          MachineBasicBlock::iterator MI, MachineInstr &Slot) {
  if (MBB.computeRegisterLiveness(&TRI, FR6809::CC, MI) ==
      MachineBasicBlock::LQR_Dead)
    return;
  int Idx = Slot.findRegisterDefOperandIdx(FR6809::CC, &TRI);
  assert(Idx >= 0 && "stack slot access without a CC def");
  Slot.removeOperand(Idx);
}

void FR6809InstrInfo::storeRegToStackSlot(
    MachineBasicBlock &MBB, MachineBasicBlock::iterator MI, Register SrcReg,
    bool isKill, int FrameIdx, const TargetRegisterClass *RC, Register VReg,
    MachineInstr::MIFlag Flags) const {
  DebugLoc DL;
  if (MI != MBB.end()) DL = MI->getDebugLoc();
  MachineFunction &MF = *MBB.getParent();
  MachineFrameInfo &MFI = MF.getFrameInfo();

  MachineMemOperand *MMO = MF.getMachineMemOperand(
      MachinePointerInfo::getFixedStack(MF, FrameIdx),
      MachineMemOperand::MOStore, MFI.getObjectSize(FrameIdx),
      MFI.getObjectAlign(FrameIdx));

  MachineInstrBuilder Slot;

  // FR16 (half) shares GR16's 16-bit DP storage -- spill it as a 16-bit slot.
  if (RC == &FR6809::GR16RegClass || RC == &FR6809::FR16RegClass)
    Slot = BuildMI(MBB, MI, DL, get(FR6809::MOV16mr))
      .addFrameIndex(FrameIdx).addImm(0)
      .addReg(SrcReg, getKillRegState(isKill)).addMemOperand(MMO);
  else if (RC == &FR6809::GR8RegClass)
    Slot = BuildMI(MBB, MI, DL, get(FR6809::MOV8mr))
      .addFrameIndex(FrameIdx).addImm(0)
      .addReg(SrcReg, getKillRegState(isKill)).addMemOperand(MMO);
  else if (RC == &FR6809::GR32RegClass)
    Slot = BuildMI(MBB, MI, DL, get(FR6809::MOV32mr))
      .addFrameIndex(FrameIdx).addImm(0)
      .addReg(SrcReg, getKillRegState(isKill)).addMemOperand(MMO);
  else if (RC == &FR6809::GR64RegClass || RC == &FR6809::VR64RegClass)
    Slot = BuildMI(MBB, MI, DL, get(FR6809::MOV64mr))
      .addFrameIndex(FrameIdx).addImm(0)
      .addReg(SrcReg, getKillRegState(isKill)).addMemOperand(MMO);
  else if (RC == &FR6809::GR128RegClass)
    Slot = BuildMI(MBB, MI, DL, get(FR6809::MOV128mr))
      .addFrameIndex(FrameIdx).addImm(0)
      .addReg(SrcReg, getKillRegState(isKill)).addMemOperand(MMO);
  else
    llvm_unreachable("Cannot store this register to stack slot!");
  keepCCForSlot(getRegisterInfo(), MBB, MI, *Slot);
}

void FR6809InstrInfo::loadRegFromStackSlot(MachineBasicBlock &MBB,
                                           MachineBasicBlock::iterator MI,
                                           Register DestReg, int FrameIdx,
                                           const TargetRegisterClass *RC,
                                           Register VReg, unsigned SubReg,
                                           MachineInstr::MIFlag Flags) const {
  DebugLoc DL;
  if (MI != MBB.end()) DL = MI->getDebugLoc();
  MachineFunction &MF = *MBB.getParent();
  MachineFrameInfo &MFI = MF.getFrameInfo();

  MachineMemOperand *MMO = MF.getMachineMemOperand(
      MachinePointerInfo::getFixedStack(MF, FrameIdx),
      MachineMemOperand::MOLoad, MFI.getObjectSize(FrameIdx),
      MFI.getObjectAlign(FrameIdx));

  MachineInstrBuilder Slot;

  // FR16 (half) shares GR16's 16-bit DP storage -- reload it as a 16-bit slot.
  if (RC == &FR6809::GR16RegClass || RC == &FR6809::FR16RegClass)
    Slot = BuildMI(MBB, MI, DL, get(FR6809::MOV16rm))
      .addReg(DestReg, getDefRegState(true)).addFrameIndex(FrameIdx)
      .addImm(0).addMemOperand(MMO);
  else if (RC == &FR6809::GR8RegClass)
    Slot = BuildMI(MBB, MI, DL, get(FR6809::MOV8rm))
      .addReg(DestReg, getDefRegState(true)).addFrameIndex(FrameIdx)
      .addImm(0).addMemOperand(MMO);
  else if (RC == &FR6809::GR32RegClass)
    Slot = BuildMI(MBB, MI, DL, get(FR6809::MOV32rm))
      .addReg(DestReg, getDefRegState(true)).addFrameIndex(FrameIdx)
      .addImm(0).addMemOperand(MMO);
  else if (RC == &FR6809::GR64RegClass || RC == &FR6809::VR64RegClass)
    Slot = BuildMI(MBB, MI, DL, get(FR6809::MOV64rm))
      .addReg(DestReg, getDefRegState(true)).addFrameIndex(FrameIdx)
      .addImm(0).addMemOperand(MMO);
  else if (RC == &FR6809::GR128RegClass)
    Slot = BuildMI(MBB, MI, DL, get(FR6809::MOV128rm))
      .addReg(DestReg, getDefRegState(true)).addFrameIndex(FrameIdx)
      .addImm(0).addMemOperand(MMO);
  else
    llvm_unreachable("Cannot store this register to stack slot!");
  keepCCForSlot(getRegisterInfo(), MBB, MI, *Slot);
}

// Split a resident i32 load/store (MOV32rm / MOV32mr) into two 16-bit halves.
// Runs after frame-index elimination, so the memory operand is fully resolved:
// `S, imm` for a stack slot or `CC, global` for an extended (absolute) address.
// The low word is accessed at displacement+2 (big-endian: base+0 = MSB = high
// word). The displacement is bumped on whatever kind of operand it is (a stack
// offset immediate or a symbol offset).
bool FR6809InstrInfo::expandPostRAPseudo(MachineInstr &MI) const {
  unsigned Opc = MI.getOpcode();

  // Whole-byte shifts (FR6809ISD::BSHL / BSRL / BSRA, see LowerShifts). The
  // carriers are big-endian DP bytes B[0] (MSB) .. B[N-1]. Left: B[i] =
  // S[i+k] ascending, then zero the low k bytes. Right: B[i] = S[i-k]
  // descending, then fill the high k bytes with 0 (logical) or the sign of
  // S[0] (arithmetic). The orders keep it correct when rd == rs (the carriers
  // of one class never partially overlap). k even -> whole words (ldd/std).
  {
    int Kind = -1;   // 0 = SHL, 1 = SRL, 2 = SRA
    switch (Opc) {
    case FR6809::BSHL16: case FR6809::BSHL32: case FR6809::BSHL64: case FR6809::BSHL128: Kind = 0; break;
    case FR6809::BSRL16: case FR6809::BSRL32: case FR6809::BSRL64: case FR6809::BSRL128: Kind = 1; break;
    case FR6809::BSRA16: case FR6809::BSRA32: case FR6809::BSRA64: case FR6809::BSRA128: Kind = 2; break;
    default: break;
    }
    if (Kind >= 0) {
      MachineBasicBlock &MBB = *MI.getParent();
      DebugLoc DL = MI.getDebugLoc();
      const TargetRegisterInfo &TRI = getRegisterInfo();
      Register Rd = MI.getOperand(0).getReg(), Rs = MI.getOperand(1).getReg();
      unsigned K = MI.getOperand(2).getImm();
      SmallVector<MCPhysReg, 8> DW, SW;
      collectDPWords(Rd, DW);
      collectDPWords(Rs, SW);
      SmallVector<MCPhysReg, 16> DB, SB;
      for (MCPhysReg W : DW) { DB.push_back(TRI.getSubReg(W, sub_hi)); DB.push_back(TRI.getSubReg(W, sub_lo)); }
      for (MCPhysReg W : SW) { SB.push_back(TRI.getSubReg(W, sub_hi)); SB.push_back(TRI.getSubReg(W, sub_lo)); }
      unsigned N = DB.size();
      if (K > N) K = N;
      bool Words = (K % 2) == 0;
      auto movB = [&](unsigned D, unsigned S) {
        BuildMI(MBB, MI, DL, get(FR6809::LDBdp)).addReg(SB[S]);
        BuildMI(MBB, MI, DL, get(FR6809::STBdp)).addReg(DB[D], RegState::Define);
      };
      auto movW = [&](unsigned D, unsigned S) {   // word indices
        BuildMI(MBB, MI, DL, get(FR6809::LDDdp)).addReg(SW[S]);
        BuildMI(MBB, MI, DL, get(FR6809::STDdp)).addReg(DW[D], RegState::Define);
      };
      // fill value: B (and D for words) = 0 or the sign of S[0], read before
      // any store can touch it (S[0] is only overwritten by the fill itself)
      auto loadFill = [&]() {
        if (Kind == 2) {
          BuildMI(MBB, MI, DL, get(FR6809::LDBdp)).addReg(SB[0]);
          BuildMI(MBB, MI, DL, get(FR6809::SGNfill));
        }
      };
      auto fillB = [&](unsigned D) {
        if (Kind == 2)
          BuildMI(MBB, MI, DL, get(FR6809::STBdp)).addReg(DB[D], RegState::Define);
        else
          BuildMI(MBB, MI, DL, get(FR6809::SETimm8), DB[D]).addImm(0);
      };
      auto fillW = [&](unsigned D) {
        if (Kind == 2)
          BuildMI(MBB, MI, DL, get(FR6809::STDdp)).addReg(DW[D], RegState::Define);
        else
          BuildMI(MBB, MI, DL, get(FR6809::SETimm16), DW[D]).addImm(0);
      };
      if (Kind == 0) {
        if (Words) {
          for (unsigned i = 0; i + K / 2 < DW.size(); ++i) movW(i, i + K / 2);
          for (unsigned i = DW.size() - K / 2; i < DW.size(); ++i) fillW(i);
        } else {
          for (unsigned i = 0; i + K < N; ++i) movB(i, i + K);
          for (unsigned i = N - K; i < N; ++i) fillB(i);
        }
      } else {
        // Copy first, then fill. With Rd == Rs the copy writes only D[K..],
        // so S[0] (= D[0]) is still intact when loadFill reads the sign.
        if (Words) {
          for (unsigned i = DW.size(); i-- > K / 2;) movW(i, i - K / 2);
          loadFill();
          for (unsigned i = 0; i < K / 2; ++i) fillW(i);
        } else {
          for (unsigned i = N; i-- > K;) movB(i, i - K);
          loadFill();
          for (unsigned i = 0; i < K; ++i) fillB(i);
        }
      }
      MI.eraseFromParent();
      return true;
    }
  }

  // Split the fused compare+branch (CMPBR16/16i/8/8i, see FR6809InstrInfo.td's
  // SDT_FR6809CmpBr comment) into the real CMPvm*/JCC pair. This runs after
  // register allocation is completely finished, so nothing can land between
  // the two anymore (that adjacency is the whole point of the fusion).
  if (Opc == FR6809::CMPBR16 || Opc == FR6809::CMPBR16i ||
      Opc == FR6809::CMPBR8  || Opc == FR6809::CMPBR8i) {
    MachineBasicBlock &MBB = *MI.getParent();
    DebugLoc DL = MI.getDebugLoc();
    bool Is16 = (Opc == FR6809::CMPBR16 || Opc == FR6809::CMPBR16i);
    bool IsImm = (Opc == FR6809::CMPBR16i || Opc == FR6809::CMPBR8i);
    unsigned CmpOpc = Is16 ? (IsImm ? FR6809::CMPvm16i : FR6809::CMPvm16)
                           : (IsImm ? FR6809::CMPvm8i  : FR6809::CMPvm8);
    BuildMI(MBB, MI, DL, get(CmpOpc))
        .add(MI.getOperand(0))   // a
        .add(MI.getOperand(1));  // b / imm
    BuildMI(MBB, MI, DL, get(FR6809::JCC))
        .add(MI.getOperand(3))   // dst
        .add(MI.getOperand(2));  // cond
    MI.eraseFromParent();
    return true;
  }

  // The i32 form (2026-12-19): == / != need Z of the whole value, the others C / N^V (see CMPvm32 / CMPZvm32).
  if (Opc == FR6809::CMPBR32 || Opc == FR6809::CMPBR32i) {
    MachineBasicBlock &MBB = *MI.getParent();
    DebugLoc DL = MI.getDebugLoc();
    unsigned Cond = MI.getOperand(2).getImm();
    bool Z = Cond == FR6809CC::COND_E || Cond == FR6809CC::COND_NE;
    if (Opc == FR6809::CMPBR32) {
      BuildMI(MBB, MI, DL, get(Z ? FR6809::CMPZvm32 : FR6809::CMPvm32))
          .add(MI.getOperand(0)).add(MI.getOperand(1));
    } else {
      uint32_t V = (uint32_t)MI.getOperand(1).getImm();
      if (Z && V == 0)
        BuildMI(MBB, MI, DL, get(FR6809::CMPZvm32z)).add(MI.getOperand(0));
      else if (Z)
        BuildMI(MBB, MI, DL, get(FR6809::CMPZvm32i)).add(MI.getOperand(0))
            .addImm(V & 0xFFFF).addImm(V >> 16);
      else if ((V & 0xFFFF) == 0)
        BuildMI(MBB, MI, DL, get(FR6809::CMPvm32ih)).add(MI.getOperand(0)).addImm(V >> 16);
      else
        BuildMI(MBB, MI, DL, get(FR6809::CMPvm32i)).add(MI.getOperand(0))
            .addImm(V & 0xFFFF).addImm((V >> 16) & 0xFF).addImm(V >> 24);
    }
    BuildMI(MBB, MI, DL, get(FR6809::JCC)).add(MI.getOperand(3)).add(MI.getOperand(2));
    MI.eraseFromParent();
    return true;
  }

  // The i64 form: orderings only (== / != become an i32 test, rewriteI64Compare).
  if (Opc == FR6809::CMPBR64 || Opc == FR6809::CMPBR64i) {
    MachineBasicBlock &MBB = *MI.getParent();
    DebugLoc DL = MI.getDebugLoc();
    if (Opc == FR6809::CMPBR64) {
      BuildMI(MBB, MI, DL, get(FR6809::CMPvm64)).add(MI.getOperand(0)).add(MI.getOperand(1));
    } else {
      uint64_t V = (uint64_t)MI.getOperand(1).getImm();
      auto MIB = BuildMI(MBB, MI, DL, get(FR6809::CMPvm64i)).add(MI.getOperand(0)).addImm(V & 0xFFFF);
      for (int Sh = 16; Sh < 64; Sh += 8) MIB.addImm((V >> Sh) & 0xFF);
    }
    BuildMI(MBB, MI, DL, get(FR6809::JCC)).add(MI.getOperand(3)).add(MI.getOperand(2));
    MI.eraseFromParent();
    return true;
  }

  // i64 + constant: from the lowest word that is not 0 upwards.
  if (Opc == FR6809::ADDvm64i) {
    MachineBasicBlock &MBB = *MI.getParent();
    DebugLoc DL = MI.getDebugLoc();
    SmallVector<MCPhysReg, 8> DW, SW;
    collectDPWords(MI.getOperand(0).getReg(), DW);
    collectDPWords(MI.getOperand(1).getReg(), SW);
    uint64_t V = (uint64_t)MI.getOperand(2).getImm();
    bool Carry = false;
    for (int i = 3; i >= 0; --i, V >>= 16) {
      unsigned W = V & 0xFFFF;
      if (!Carry && W == 0 && DW[i] == SW[i]) continue;
      BuildMI(MBB, MI, DL, get(FR6809::LDDdp)).addReg(SW[i]);
      if (Carry) {
        BuildMI(MBB, MI, DL, get(FR6809::ADCBimm)).addImm(W & 0xFF);
        BuildMI(MBB, MI, DL, get(FR6809::ADCAimm)).addImm(W >> 8);
      } else if (W) {
        BuildMI(MBB, MI, DL, get(FR6809::ADDDimm)).addImm(W);
        Carry = true;
      }
      BuildMI(MBB, MI, DL, get(FR6809::STDdp)).addReg(DW[i], RegState::Define);
    }
    MI.eraseFromParent();
    return true;
  }

  // and / or / xor with a constant, word by word: a byte the constant leaves alone costs nothing (2026-12-19).
  {
    int Op = -1;   // 0 = and, 1 = or, 2 = xor
    switch (Opc) {
    case FR6809::ANDvm16i: case FR6809::ANDvm32i: case FR6809::ANDvm64i: Op = 0; break;
    case FR6809::ORvm16i:  case FR6809::ORvm32i:  case FR6809::ORvm64i:  Op = 1; break;
    case FR6809::XORvm16i: case FR6809::XORvm32i: case FR6809::XORvm64i: Op = 2; break;
    default: break;
    }
    if (Op >= 0) {
      static const unsigned OpA[] = {FR6809::ANDAimm, FR6809::ORAimm, FR6809::EORAimm};
      static const unsigned OpB[] = {FR6809::ANDBimm, FR6809::ORBimm, FR6809::EORBimm};
      MachineBasicBlock &MBB = *MI.getParent();
      DebugLoc DL = MI.getDebugLoc();
      SmallVector<MCPhysReg, 8> DW, SW;
      collectDPWords(MI.getOperand(0).getReg(), DW);
      collectDPWords(MI.getOperand(1).getReg(), SW);
      uint64_t V = (uint64_t)MI.getOperand(2).getImm();
      unsigned Keep = Op == 0 ? 0xFF : 0;
      for (unsigned i = 0, e = DW.size(); i < e; ++i) {
        unsigned W = (V >> (16 * (e - 1 - i))) & 0xFFFF, Hi = W >> 8, Lo = W & 0xFF;
        if ((Op == 0 && W == 0) || (Op == 1 && W == 0xFFFF)) {
          BuildMI(MBB, MI, DL, get(FR6809::SETimm16), DW[i]).addImm(W);
          continue;
        }
        if (Hi == Keep && Lo == Keep && DW[i] == SW[i])
          continue;
        BuildMI(MBB, MI, DL, get(FR6809::LDDdp)).addReg(SW[i]);
        if (Hi != Keep) BuildMI(MBB, MI, DL, get(OpA[Op])).addImm(Hi);
        if (Lo != Keep) BuildMI(MBB, MI, DL, get(OpB[Op])).addImm(Lo);
        BuildMI(MBB, MI, DL, get(FR6809::STDdp)).addReg(DW[i], RegState::Define);
      }
      MI.eraseFromParent();
      return true;
    }
  }

  // Materialise a 32-bit constant into the two big-endian DP words. The high/low
  // words are sliced in C++ (correct unsigned masking) and loaded with plain
  // 16-bit immediates -- the assembler's `/` is signed, so slicing a high-bit-
  // set constant in the AsmString (#v/65536) borrowed wrong (off by one in the
  // high word).
  if (Opc == FR6809::SETi32) {
    MachineBasicBlock &MBB = *MI.getParent();
    const TargetRegisterInfo &TRI = getRegisterInfo();
    DebugLoc DL = MI.getDebugLoc();
    Register Dst = MI.getOperand(0).getReg();
    uint32_t V = (uint32_t)MI.getOperand(1).getImm();
    BuildMI(MBB, MI, DL, get(FR6809::SETimm16),
            TRI.getSubReg(Dst, llvm::sub_word_hi))
        .addImm((V >> 16) & 0xFFFF);
    BuildMI(MBB, MI, DL, get(FR6809::SETimm16),
            TRI.getSubReg(Dst, llvm::sub_word_lo))
        .addImm(V & 0xFFFF);
    MI.eraseFromParent();
    return true;
  }

  // Materialise a 64-bit constant into the four big-endian DP words (same
  // unsigned-slice-in-C++ reasoning as SETi32).
  if (Opc == FR6809::SETi64) {
    MachineBasicBlock &MBB = *MI.getParent();
    const TargetRegisterInfo &TRI = getRegisterInfo();
    DebugLoc DL = MI.getDebugLoc();
    Register Dst = MI.getOperand(0).getReg();
    uint64_t V = (uint64_t)MI.getOperand(1).getImm();
    // word 0 = MSB .. word 3 = LSB; reached by dword half then word half.
    unsigned DwIdx[] = {llvm::sub_dword_hi, llvm::sub_dword_lo};
    unsigned WdIdx[] = {llvm::sub_word_hi, llvm::sub_word_lo};
    for (unsigned d = 0; d < 2; ++d)
      for (unsigned w = 0; w < 2; ++w) {
        unsigned WordNo = d * 2 + w; // 0 = MSB
        unsigned Shift = (3 - WordNo) * 16;
        Register Sub = TRI.getSubReg(TRI.getSubReg(Dst, DwIdx[d]), WdIdx[w]);
        BuildMI(MBB, MI, DL, get(FR6809::SETimm16), Sub)
            .addImm((V >> Shift) & 0xFFFF);
      }
    MI.eraseFromParent();
    return true;
  }

  bool Is64 = (Opc == FR6809::MOV64rm || Opc == FR6809::MOV64mr);
  bool Is128 = (Opc == FR6809::MOV128rm || Opc == FR6809::MOV128mr);
  if (Opc != FR6809::MOV32rm && Opc != FR6809::MOV32mr && !Is64 && !Is128)
    return false;

  MachineBasicBlock &MBB = *MI.getParent();
  DebugLoc DL = MI.getDebugLoc();
  bool IsLoad = (Opc == FR6809::MOV32rm || Opc == FR6809::MOV64rm ||
                 Opc == FR6809::MOV128rm);

  // Operand layout: load  = [reg dst, base, disp]
  //                 store = [base, disp, reg src]
  const MachineOperand &RegOp = IsLoad ? MI.getOperand(0) : MI.getOperand(2);
  const MachineOperand &Base  = IsLoad ? MI.getOperand(1) : MI.getOperand(0);
  const MachineOperand &Disp  = IsLoad ? MI.getOperand(2) : MI.getOperand(1);
  Register Reg = RegOp.getReg();
  bool Kill = RegOp.isKill();

  auto addDisp = [&](const MachineInstrBuilder &MIB, int Add) {
    if (Disp.isImm())
      MIB.addImm(Disp.getImm() + Add);
    else if (Disp.isGlobal())
      MIB.addGlobalAddress(Disp.getGlobal(), Disp.getOffset() + Add,
                           Disp.getTargetFlags());
    else if (Disp.isCPI())
      MIB.addConstantPoolIndex(Disp.getIndex(), Disp.getOffset() + Add,
                               Disp.getTargetFlags());
    else
      MIB.add(Disp);
  };

  // A wide carrier is a run of adjacent 16-bit DP words. Enumerate them in
  // big-endian order (high word at the lower DP address = displacement +0) and
  // emit one 16-bit access per word at displacement +2*i. Width-agnostic: the
  // same word loop serves GR32/GR64/GR128 (and matches copyPhysReg's order).
  struct Half { Register Sub; int Off; };
  SmallVector<Half, 8> Halves;
  SmallVector<MCPhysReg, 8> Words;
  collectDPWords(Reg, Words);
  for (unsigned i = 0, e = Words.size(); i < e; ++i)
    Halves.push_back({Words[i], (int)(i * 2)});
  int LastOff = Halves.back().Off;
  for (const Half &H : Halves) {
    Register Sub = H.Sub;
    bool KillHalf = Kill && H.Off == LastOff; // last use kills the whole reg
    if (IsLoad) {
      auto MIB = BuildMI(MBB, MI, DL, get(FR6809::MOV16rm))
                     .addReg(Sub, getDefRegState(true));
      MIB.add(Base);
      addDisp(MIB, H.Off);
    } else {
      auto MIB = BuildMI(MBB, MI, DL, get(FR6809::MOV16mr));
      MIB.add(Base);
      addDisp(MIB, H.Off);
      MIB.addReg(Sub, getKillRegState(KillHalf));
    }
  }
  MI.eraseFromParent();
  return true;
}

void FR6809InstrInfo::collectDPWords(Register Reg,
                                    SmallVectorImpl<MCPhysReg> &Words) const {
  const TargetRegisterInfo &TRI = getRegisterInfo();
  // XW16 = the words under the extra vector registers V8..V29 (DP $50-$FF).
  if (FR6809::GR16RegClass.contains(Reg) || FR6809::XW16RegClass.contains(Reg)) {
    Words.push_back(Reg);
    return;
  }
  for (MCPhysReg Sub : TRI.subregs(Reg))
    if (FR6809::GR16RegClass.contains(Sub) || FR6809::XW16RegClass.contains(Sub))
      Words.push_back(Sub);
  // DP-address ascending = big-endian (high word at the lower address) = MSB
  // first, which is the order both the copy and the spill expansion expect.
  llvm::sort(Words, [&](MCPhysReg A, MCPhysReg B) {
    return TRI.getEncodingValue(A) < TRI.getEncodingValue(B);
  });
}

void FR6809InstrInfo::copyPhysReg(MachineBasicBlock &MBB,
                                  MachineBasicBlock::iterator I,
                                  const DebugLoc &DL, Register DestReg,
                                  Register SrcReg, bool KillSrc,
                                  bool RenamableDest, bool RenamableSrc) const {
  // VM model: imaginary registers live in the direct page, the real D/B
  // accumulator is fixed scratch. A copy is realised by loading the source's DP
  // slot into the accumulator and/or storing the accumulator into the
  // destination's DP slot. The accumulator is never live across instructions;
  // CC, however, CAN be live (between a compare and its branch), and ldd/std/
  // ldb/stb all clobber CC -- so the LDDdp/STDdp/LDBdp/STBdp pseudos declare
  // Defs=[CC] to keep the scheduler from inserting a copy into a flags-live
  // region.
  bool DestD  = (DestReg == FR6809::D);
  bool SrcD   = (SrcReg == FR6809::D);
  bool DestI16 = FR6809::GR16RegClass.contains(DestReg);
  bool SrcI16  = FR6809::GR16RegClass.contains(SrcReg);

  // Materialise the condition codes into an imaginary register (low byte = CC).
  // The SETCC lowering's "Convert" path copies CC into a GP reg for compares
  // that derive the boolean from a flag bit (unsigned / equality / the FP16
  // compare). `tfr cc,b` is the only way to read CC into a register.
  if (SrcReg == FR6809::CC && DestI16) {
    // CCtoDP (tfr cc,b; clra; std) clobbers CC. When the SETCC lowering is run
    // twice on one compare (e.g. the same `a != b` used as a condition and as a
    // select), the DAG emits two COPYs from $cc back to back after the compare;
    // the second then captured the flags of the first copy's std (Z of the
    // stored CC byte) -- a 4-way `||` of u32 != in sw/vgm came out "not equal"
    // while the selects on the first copies were right (2026-11-24). If CC is
    // still read after this copy, keep it with pshs cc / puls cc.
    bool CCLiveAfter =
        MBB.computeRegisterLiveness(&getRegisterInfo(), FR6809::CC,
                                    std::next(I)) != MachineBasicBlock::LQR_Dead;
    if (CCLiveAfter)
      BuildMI(MBB, I, DL, get(FR6809::PSHScc));
    BuildMI(MBB, I, DL, get(FR6809::CCtoDP), DestReg);
    if (CCLiveAfter)
      BuildMI(MBB, I, DL, get(FR6809::PULScc));
    return;
  }

  if (DestReg == FR6809::S && SrcI16) {
    BuildMI(MBB, I, DL, get(FR6809::DPtoS)).addReg(SrcReg, getKillRegState(KillSrc));
    return;
  }

  // The ldd/std (etc.) that realise the copy clobber CC. If CC is still live at
  // this point -- the classic case is a loop-carried copy that PHI elimination
  // dropped between a compare and its conditional branch -- bracket the copy
  // with pshs cc / puls cc so the flags survive. computeRegisterLiveness scans
  // forward for a CC use; treat Unknown conservatively as live.
  bool CCLive = MBB.computeRegisterLiveness(&getRegisterInfo(), FR6809::CC, I) !=
                MachineBasicBlock::LQR_Dead;
  if (CCLive)
    BuildMI(MBB, I, DL, get(FR6809::PSHScc));
  auto RestoreCC = [&]() {
    if (CCLive)
      BuildMI(MBB, I, DL, get(FR6809::PULScc));
  };
  // S -> a DP word: the address of the outgoing stack arguments (passed to the
  // callee in P7). leax 0,s / stx; one byte up inside a pshs cc bracket.
  if (SrcReg == FR6809::S && DestI16) {
    BuildMI(MBB, I, DL, get(FR6809::LEAframe), DestReg).addImm(CCLive ? 1 : 0);
    RestoreCC();
    return;
  }

  // D (accumulator) on either side: a single 16-bit transfer through D.
  if (DestD || SrcD) {
    if (SrcI16)   // D <- source DP word
      BuildMI(MBB, I, DL, get(FR6809::LDDdp))
        .addReg(SrcReg, getKillRegState(KillSrc));
    if (DestI16)  // dest DP word <- D
      BuildMI(MBB, I, DL, get(FR6809::STDdp)).addReg(DestReg, RegState::Define);
    RestoreCC();
    return;
  }

  // Same-class DP-carried copy (GR16/GR32/GR64/GR128). Every wide carrier is a
  // run of adjacent 16-bit DP words; a copy moves each word through D, MSB->LSB.
  // Width-agnostic: enumerate the register's 16-bit sub-words (sorted by DP
  // address = big-endian order) and loop, so all carrier sizes share one path.
  auto isDPClass = [&](Register R) {
    return FR6809::GR16RegClass.contains(R) || FR6809::GR32RegClass.contains(R) ||
           FR6809::GR64RegClass.contains(R) || FR6809::GR128RegClass.contains(R) ||
           FR6809::VR64RegClass.contains(R);           // V8..V29 (DP $50-$FF) are VR64 only
  };
  if (isDPClass(DestReg) && isDPClass(SrcReg)) {
    SmallVector<MCPhysReg, 8> SrcW, DstW;
    collectDPWords(SrcReg, SrcW);
    collectDPWords(DestReg, DstW);
    assert(SrcW.size() == DstW.size() && "carrier word-count mismatch");
    for (unsigned i = 0, e = SrcW.size(); i < e; ++i) {
      BuildMI(MBB, I, DL, get(FR6809::LDDdp))
        .addReg(SrcW[i], getKillRegState(KillSrc && i + 1 == e));
      BuildMI(MBB, I, DL, get(FR6809::STDdp)).addReg(DstW[i], RegState::Define);
    }
    RestoreCC();
    return;
  }

  bool DestB  = (DestReg == FR6809::B);
  bool SrcB   = (SrcReg == FR6809::B);
  bool DestI8 = FR6809::GR8RegClass.contains(DestReg);
  bool SrcI8  = FR6809::GR8RegClass.contains(SrcReg);
  if ((DestB || DestI8) && (SrcB || SrcI8)) {
    if (SrcI8)
      BuildMI(MBB, I, DL, get(FR6809::LDBdp))
        .addReg(SrcReg, getKillRegState(KillSrc));
    if (DestI8)
      BuildMI(MBB, I, DL, get(FR6809::STBdp)).addReg(DestReg, RegState::Define);
    RestoreCC();
    return;
  }

  llvm_unreachable("Impossible reg-to-reg copy");
}

unsigned FR6809InstrInfo::removeBranch(MachineBasicBlock &MBB,
                                       int *BytesRemoved) const {
  assert(!BytesRemoved && "code size not handled");

  MachineBasicBlock::iterator I = MBB.end();
  unsigned Count = 0;

  while (I != MBB.begin()) {
    --I;
    if (I->isDebugInstr())
      continue;
    if (I->getOpcode() != FR6809::JMP &&
        I->getOpcode() != FR6809::JCC)
      break;
    // Remove the branch.
    I->eraseFromParent();
    I = MBB.end();
    ++Count;
  }

  return Count;
}

bool FR6809InstrInfo::
reverseBranchCondition(SmallVectorImpl<MachineOperand> &Cond) const {
  assert(Cond.size() == 1 && "Invalid Xbranch condition!");

  FR6809CC::CondCodes CC = static_cast<FR6809CC::CondCodes>(Cond[0].getImm());

  switch (CC) {
  default: llvm_unreachable("Invalid branch condition!");
  case FR6809CC::COND_E:
    CC = FR6809CC::COND_NE;
    break;
  case FR6809CC::COND_NE:
    CC = FR6809CC::COND_E;
    break;
  case FR6809CC::COND_L:
    CC = FR6809CC::COND_GE;
    break;
  case FR6809CC::COND_GE:
    CC = FR6809CC::COND_L;
    break;
  case FR6809CC::COND_HS:
    CC = FR6809CC::COND_LO;
    break;
  case FR6809CC::COND_LO:
    CC = FR6809CC::COND_HS;
    break;
  }

  Cond[0].setImm(CC);
  return false;
}

bool FR6809InstrInfo::analyzeBranch(MachineBasicBlock &MBB,
                                    MachineBasicBlock *&TBB,
                                    MachineBasicBlock *&FBB,
                                    SmallVectorImpl<MachineOperand> &Cond,
                                    bool AllowModify) const {
  // Start from the bottom of the block and work up, examining the
  // terminator instructions.
  MachineBasicBlock::iterator I = MBB.end();
  while (I != MBB.begin()) {
    --I;
    if (I->isDebugInstr())
      continue;

    // Working from the bottom, when we see a non-terminator
    // instruction, we're done.
    if (!isUnpredicatedTerminator(*I))
      break;

    // A terminator that isn't a branch can't easily be handled
    // by this analysis.
    if (!I->isBranch())
      return true;

    // Cannot handle indirect branches (computed goto and jump-table dispatch).
    if (I->getOpcode() == FR6809::BRIND16 ||
        I->getOpcode() == FR6809::BR_JT16)
      return true;

    // Cannot handle the fused compare+branch pseudos (CMPBR16/16i/8/8i):
    // reconstructing one from the generic (TBB, FBB, Cond) interface would
    // need the original compare operands, which that interface has nowhere to
    // carry -- reversing/rebuilding via insertBranch would silently drop the
    // compare and branch on stale/undefined CC. Safe to just decline to
    // analyze; these stay fused all the way to expandPostRAPseudo regardless,
    // so branch-folding-style passes simply skip optimizing this block's
    // terminator instead of risking a miscompile.
    if (I->getOpcode() == FR6809::CMPBR16  || I->getOpcode() == FR6809::CMPBR16i ||
        I->getOpcode() == FR6809::CMPBR64  || I->getOpcode() == FR6809::CMPBR64i ||
        I->getOpcode() == FR6809::CMPBR32  || I->getOpcode() == FR6809::CMPBR32i ||
        I->getOpcode() == FR6809::CMPBR8   || I->getOpcode() == FR6809::CMPBR8i)
      return true;

    // Handle unconditional branches.
    if (I->getOpcode() == FR6809::JMP) {
      if (!AllowModify) {
        TBB = I->getOperand(0).getMBB();
        continue;
      }

      // If the block has any instructions after a JMP, delete them.
      MBB.erase(std::next(I), MBB.end());
      Cond.clear();
      FBB = nullptr;

      // Delete the JMP if it's equivalent to a fall-through.
      if (MBB.isLayoutSuccessor(I->getOperand(0).getMBB())) {
        TBB = nullptr;
        I->eraseFromParent();
        I = MBB.end();
        continue;
      }

      // TBB is used to indicate the unconditinal destination.
      TBB = I->getOperand(0).getMBB();
      continue;
    }

    // Handle conditional branches.
    assert(I->getOpcode() == FR6809::JCC && "Invalid conditional branch");
    FR6809CC::CondCodes BranchCode =
      static_cast<FR6809CC::CondCodes>(I->getOperand(1).getImm());
    if (BranchCode == FR6809CC::COND_INVALID)
      return true;  // Can't handle weird stuff.

    // Working from the bottom, handle the first conditional branch.
    if (Cond.empty()) {
      FBB = TBB;
      TBB = I->getOperand(0).getMBB();
      Cond.push_back(MachineOperand::CreateImm(BranchCode));
      continue;
    }

    // Handle subsequent conditional branches. Only handle the case where all
    // conditional branches branch to the same destination.
    assert(Cond.size() == 1);
    assert(TBB);

    // Only handle the case where all conditional branches branch to
    // the same destination.
    if (TBB != I->getOperand(0).getMBB())
      return true;

    FR6809CC::CondCodes OldBranchCode = (FR6809CC::CondCodes)Cond[0].getImm();
    // If the conditions are the same, we can leave them alone.
    if (OldBranchCode == BranchCode)
      continue;

    return true;
  }

  return false;
}

unsigned FR6809InstrInfo::insertBranch(MachineBasicBlock &MBB,
                                       MachineBasicBlock *TBB,
                                       MachineBasicBlock *FBB,
                                       ArrayRef<MachineOperand> Cond,
                                       const DebugLoc &DL,
                                       int *BytesAdded) const {
  // Shouldn't be a fall through.
  assert(TBB && "insertBranch must not be told to insert a fallthrough");
  assert((Cond.size() == 1 || Cond.size() == 0) &&
         "FR6809 branch conditions have one component!");
  assert(!BytesAdded && "code size not handled");

  if (Cond.empty()) {
    // Unconditional branch?
    assert(!FBB && "Unconditional branch with multiple successors!");
    BuildMI(&MBB, DL, get(FR6809::JMP)).addMBB(TBB);
    return 1;
  }

  // Conditional branch.
  unsigned Count = 0;
  BuildMI(&MBB, DL, get(FR6809::JCC)).addMBB(TBB).addImm(Cond[0].getImm());
  ++Count;

  if (FBB) {
    // Two-way Conditional branch. Insert the second branch.
    BuildMI(&MBB, DL, get(FR6809::JMP)).addMBB(FBB);
    ++Count;
  }
  return Count;
}

/// GetInstSize - Return the number of bytes of code the specified
/// instruction may be.  This returns the maximum number of bytes.
///
unsigned FR6809InstrInfo::getInstSizeInBytes(const MachineInstr &MI) const {
  const MCInstrDesc &Desc = MI.getDesc();

  switch (Desc.getOpcode()) {
  case TargetOpcode::CFI_INSTRUCTION:
  case TargetOpcode::EH_LABEL:
  case TargetOpcode::IMPLICIT_DEF:
  case TargetOpcode::KILL:
  case TargetOpcode::DBG_VALUE:
    return 0;
  case TargetOpcode::INLINEASM:
  case TargetOpcode::INLINEASM_BR: {
    const MachineFunction *MF = MI.getParent()->getParent();
    const TargetInstrInfo &TII = *MF->getSubtarget().getInstrInfo();
    return TII.getInlineAsmLength(MI.getOperand(0).getSymbolName(),
                                  MF->getTarget().getMCAsmInfo());
  }
  case TargetOpcode::BUNDLE:
    return getInstBundleSize(MI);
  }

  return Desc.getSize();
}
