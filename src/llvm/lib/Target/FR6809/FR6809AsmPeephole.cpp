//===-- FR6809AsmPeephole.cpp - Clean up the lines of one basic block -----===//
//
// Most instructions of this backend are templates of several 6809 lines (ldd / op / std), so the seams between them,
// and their insides, hold loads of what D already has and stores of what the register already has. Those lines do not
// exist as MachineInstrs; they are removed here, on the text, one basic block at a time (2026-12-21).
//
//  forward:  every byte of A, B and the direct page has a value number. A load or store that changes nothing goes.
//  backward: a load into A / B nobody reads goes, and a store to a direct-page byte written again before it is read.
//
// N, Z, V and C are followed as well: a line only goes when the flags it sets are the ones already there, or unused.
// An instruction with a `*+n` skip is left alone from that line on. A line this file does not know forgets everything.
//===----------------------------------------------------------------------===//

#include "FR6809AsmPeephole.h"
#include "llvm/ADT/BitVector.h"
#include "llvm/ADT/DenseMap.h"
#include "llvm/ADT/StringMap.h"
#include "llvm/ADT/StringSwitch.h"
using namespace llvm;

namespace {
enum { A = 1, B = 2, NZV = 4, C = 8, ALL = 15 };
enum Mode { None, Imm, DP, Window, Other };
enum Kind { Unknown, Load, Store, Alu, Cmp, Inh, Rmw, Branch, Call, End, Neutral };

struct Line {
  std::string Text, Op, Arg;
  bool Keep = false, Dead = false;
  Kind K = Unknown;
  Mode M = None;
  int Val = 0;               // DP address, or the immediate
  bool Num = false;          // Val is valid for an immediate
  unsigned Size = 0;         // bytes of the access
  unsigned Def = 0, Use = 0; // of A B NZV C
};

bool number(StringRef S, int &V) {
  S = S.trim();
  V = 0;
  while (true) {
    auto [H, T] = S.split('+');
    H = H.trim();
    int X;
    if (H.starts_with("$") ? H.drop_front().getAsInteger(16, X) : H.getAsInteger(10, X))
      return false;
    V += X;
    if (T.empty())
      return true;
    S = T;
  }
}

void decode(Line &L) {
  StringRef T = StringRef(L.Text).trim();
  size_t I = T.find_first_of(" \t");
  L.Op = T.substr(0, I).str();
  L.Arg = I == StringRef::npos ? "" : T.substr(I).trim().str();
  StringRef O = L.Op, R = L.Arg;
  if (R.empty())
    L.M = None;
  else if (R[0] == '#') {
    L.M = Imm;
    L.Num = number(R.drop_front(), L.Val);
  } else if (R[0] == '<') {
    if (!number(R.drop_front(), L.Val) || L.Val < 0 || L.Val > 254)
      return;
    L.M = DP;
  } else if (R.starts_with("$FF8") && R.size() == 5 && R[4] >= '0' && R[4] <= '7')
    L.M = Window;
  else if (R.ends_with(",x") || R.ends_with(",s") || R.ends_with(",y") || R.ends_with(",u"))
    L.M = Other;
  else if (R[0] == '$')
    return;                                              // a device: it may write the direct page (SIMD, FPU)
  else
    L.M = None;
  bool Mem = L.M != None;
  auto Set = [&](Kind K, unsigned Size, unsigned Def, unsigned Use) { L.K = K; L.Size = Size; L.Def = Def; L.Use = Use; };
  auto Reg = [&](char X) { return X == 'a' ? A : X == 'b' ? B : A | B; };
  if (Mem && (O == "lda" || O == "ldb" || O == "ldd")) return Set(Load, O == "ldd" ? 2 : 1, Reg(O[2]) | NZV, 0);
  if (Mem && O == "ldx") return Set(Cmp, 2, NZV, 0);
  if (Mem && L.M != Imm && (O == "sta" || O == "stb" || O == "std")) return Set(Store, O == "std" ? 2 : 1, NZV, Reg(O[2]));
  if (Mem && O.size() == 4 && (O[3] == 'a' || O[3] == 'b')) {
    StringRef P = O.take_front(3);
    unsigned X = Reg(O[3]);
    if (P == "add" || P == "sub") return Set(Alu, 1, X | NZV | C, X);
    if (P == "adc" || P == "sbc") return Set(Alu, 1, X | NZV | C, X | C);
    if (P == "and" || P == "eor") return Set(Alu, 1, X | NZV, X);
    if (P == "cmp") return Set(Cmp, 1, NZV | C, X);
    if (P == "bit") return Set(Cmp, 1, NZV, X);
  }
  if (Mem && (O == "ora" || O == "orb")) return Set(Alu, 1, Reg(O[2]) | NZV, Reg(O[2]));
  if (Mem && (O == "addd" || O == "subd")) return Set(Alu, 2, A | B | NZV | C, A | B);
  if (Mem && O == "cmpd") return Set(Cmp, 2, NZV | C, A | B);
  if (!Mem && R.empty() && O.size() == 4 && (O[3] == 'a' || O[3] == 'b')) {
    StringRef P = O.take_front(3);
    unsigned X = Reg(O[3]);
    if (P == "clr") return Set(Inh, 0, X | NZV | C, 0);
    if (P == "rol" || P == "ror") return Set(Inh, 0, X | NZV | C, X | C);
    if (P == "asl" || P == "lsl" || P == "neg" || P == "com") return Set(Inh, 0, X | NZV | C, X);
    if (P == "lsr" || P == "asr") return Set(Inh, 0, X | NZV | C, X);     // V stays, but nothing asks for it
    if (P == "inc" || P == "dec") return Set(Inh, 0, X | NZV, X);
    if (P == "tst") return Set(Cmp, 0, NZV, X);
  }
  if (O == "mul") return Set(Inh, 0, A | B | NZV | C, A | B);             // (N and V stay)
  if (O == "sex") return Set(Inh, 0, A | NZV, B);
  if (O == "tfr" && R == "a,b") return Set(Inh, 0, B, A);
  if (O == "tfr" && R == "b,a") return Set(Inh, 0, A, B);
  if (L.M == DP && O.size() == 3) {
    if (O == "rol" || O == "ror") return Set(Rmw, 1, NZV | C, C);
    if (O == "asl" || O == "lsl" || O == "neg" || O == "com" || O == "clr") return Set(Rmw, 1, NZV | C, 0);
    if (O == "lsr" || O == "asr") return Set(Rmw, 1, NZV | C, 0);
    if (O == "inc" || O == "dec") return Set(Rmw, 1, NZV, 0);
    if (O == "tst") return Set(Cmp, 1, NZV, 0);
  }
  if (O == "leas") return Set(Neutral, 0, 0, 0);
  if (O == "jsr") return Set(Call, 0, 0, A | B);                          // no routine takes flags
  if (O == "rts") return Set(End, 0, 0, A | B);
  if (O == "bra" || O == "lbra" || O == "jmp") return Set(Branch, 0, 0, A | B);
  if (O == "bsr" || O == "lbsr") return;
  StringRef CC = O;
  if (CC.consume_front("lb") || CC.consume_front("b")) {
    bool NoC = CC == "ne" || CC == "eq" || CC == "mi" || CC == "pl" || CC == "ge" || CC == "lt" || CC == "gt" || CC == "le";
    return Set(Branch, 0, 0, NoC ? ALL & ~C : ALL);
  }
}

struct Values {
  unsigned Next = 1 << 16, RA, RB, FA = 0, FB = 0;       // FA:FB = the value N Z V belong to (V = 0); 0 = unknown
  DenseMap<int, unsigned> Mem;
  StringMap<unsigned> Sym;
  Values() { reset(); }
  void reset() { RA = Next++; RB = Next++; FA = FB = 0; Mem.clear(); }
  unsigned byte(int Addr) { auto [I, New] = Mem.try_emplace(Addr, Next); if (New) ++Next; return I->second; }
  unsigned imm(const Line &L, int Shift) {               // constants 0-255 are their own number (+ 1)
    if (L.Num) return ((L.Val >> Shift) & 0xFF) + 1;
    auto [I, New] = Sym.try_emplace(L.Arg + (Shift ? "/1" : L.Size == 2 ? "/0" : "/b"), Next); if (New) ++Next; return I->second;
  }
};
} // namespace

static void forward(std::vector<Line> &V, bool FlagsDie) {
  // Are these flags overwritten before anything reads them?
  auto Unused = [&](size_t I, unsigned F) {
    for (++I; I < V.size(); ++I) {
      if (V[I].Dead) continue;
      if (V[I].K == Unknown || (V[I].Use & F)) return false;
      if (V[I].K == Call || V[I].K == End) return true;
      if (V[I].K == Branch) {           // (a conditional one that reads other flags than F; an unconditional one)
        if (V[I].Keep || !FlagsDie) return false;
        continue;
      }
      if (!(F &= ~V[I].Def)) return true;
    }
    return FlagsDie;
  };
  Values S;
  for (size_t I = 0; I < V.size(); ++I) {
    Line &L = V[I];
    if (L.Keep || L.K == Unknown || L.K == Call) { S.reset(); continue; }
    if (L.K == Branch || L.K == End || L.K == Neutral) continue;
    char R = L.Op.back();
    bool HasA = R != 'b', HasB = R != 'a';
    if (L.K == Load) {
      unsigned NA = S.RA, NB = S.RB;
      if (L.M == DP) {
        if (HasA) NA = S.byte(L.Val);
        if (HasB) NB = S.byte(L.Val + (L.Size == 2));
      } else if (L.M == Imm) {
        if (HasA) NA = S.imm(L, L.Size == 2 ? 8 : 0);
        if (HasB) NB = S.imm(L, 0);
      } else {
        if (HasA) NA = S.Next++;
        if (HasB) NB = S.Next++;
      }
      unsigned FA = HasA ? NA : 0, FB = HasB ? NB : 0;
      if (NA == S.RA && NB == S.RB && ((S.FA == FA && S.FB == FB && (FA || FB)) || Unused(I, NZV))) { L.Dead = true; continue; }
      S.RA = NA; S.RB = NB; S.FA = FA; S.FB = FB;
      continue;
    }
    if (L.K == Store) {
      unsigned FA = HasA ? S.RA : 0, FB = HasB ? S.RB : 0;
      if (L.M == DP) {
        bool Same = (!HasA || S.byte(L.Val) == S.RA) && (!HasB || S.byte(L.Val + (L.Size == 2)) == S.RB);
        if (Same && ((S.FA == FA && S.FB == FB) || Unused(I, NZV))) { L.Dead = true; continue; }
        if (HasA) S.Mem[L.Val] = S.RA;
        if (HasB) S.Mem[L.Val + (L.Size == 2)] = S.RB;
      }
      S.FA = FA; S.FB = FB;
      continue;
    }
    if ((L.Op == "anda" || L.Op == "andb") && L.M == Imm && L.Num) {
      bool IsA = L.Op == "anda";
      if (L.Val == 255 && ((IsA ? S.FA == S.RA && !S.FB : S.FB == S.RB && !S.FA) || Unused(I, NZV))) { L.Dead = true; continue; }
      if (L.Val == 0 && Unused(I, C)) { L.Text = IsA ? "\tclra" : "\tclrb"; decode(L); }
    }
    if (L.Op == "clra" || L.Op == "clrb") {
      unsigned &X = L.Op == "clra" ? S.RA : S.RB;
      if (X == 1 && Unused(I, NZV | C)) { L.Dead = true; continue; }
      X = 1;
      S.FA = L.Op == "clra" ? 1 : 0; S.FB = L.Op == "clrb" ? 1 : 0;
      continue;
    }
    // cmp #0: N Z V as the load or store that put the value there left them, and C = 0.
    if (L.K == Cmp && L.M == Imm && L.Num && L.Val == 0 && L.Op.size() == 4 && L.Op[3] != 'x') {
      if (S.FA == (HasA ? S.RA : 0) && S.FB == (HasB ? S.RB : 0) && Unused(I, C)) { L.Dead = true; continue; }
      S.FA = HasA ? S.RA : 0; S.FB = HasB ? S.RB : 0;
      continue;
    }
    if (L.Op == "tfr") { (L.Arg == "a,b" ? S.RB : S.RA) = L.Arg == "a,b" ? S.RA : S.RB; continue; }
    if (L.K == Rmw) S.Mem[L.Val] = S.Next++;
    if (L.Def & A) S.RA = S.Next++;
    if (L.Def & B) S.RB = S.Next++;
    S.FA = S.FB = 0;
  }
}

static void backward(std::vector<Line> &V) {
  unsigned Live = ALL;
  BitVector Gone(256);       // direct-page bytes written again before anything reads them
  for (size_t I = V.size(); I-- > 0;) {
    Line &L = V[I];
    if (L.Dead) continue;
    if (L.Keep || L.K == Unknown || L.K == Branch) { Live = ALL; Gone.reset(); continue; }
    if (L.K == Call || L.K == End) { Live = L.Use; Gone.reset(); continue; }
    bool Pure = (L.K == Load && (L.M == DP || L.M == Imm)) || L.Op == "tfr" || L.Op == "clra" || L.Op == "clrb" ||
                (L.K == Store && L.M == DP && Gone[L.Val] && (L.Size == 1 || Gone[L.Val + 1]));
    if (Pure && !(L.Def & Live)) { L.Dead = true; continue; }
    if (L.M == DP)
      for (unsigned J = 0; J < L.Size; ++J)
        Gone[L.Val + J] = L.K == Store;
    Live = (Live & ~L.Def) | L.Use;
  }
}

std::string llvm::FR6809CleanLines(ArrayRef<std::string> Insts, bool FlagsDie) {
  std::vector<Line> V;
  for (const std::string &T : Insts) {
    bool Skip = false;       // from the first `*+n` on (they all skip forward)
    SmallVector<StringRef, 16> Ls;
    StringRef(T).split(Ls, '\n', -1, false);
    for (StringRef S : Ls) {
      if (S.trim().empty()) continue;
      Skip |= S.contains('*');
      Line L;
      L.Text = S.str();
      L.Keep = Skip;
      decode(L);
      V.push_back(std::move(L));
    }
  }
  forward(V, FlagsDie);
  backward(V);
  std::string R;
  for (const Line &L : V)
    if (!L.Dead)
      R += L.Text + "\n";
  if (!R.empty())
    R.pop_back();
  return R;
}
