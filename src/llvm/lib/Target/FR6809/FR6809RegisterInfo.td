//===-- FR6809RegisterInfo.td - FR6809 Register defs -------*- tablegen -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
//  FR6809 register model = a VIRTUAL MACHINE realised on the 6809.
//
//  The registers the register allocator sees are NOT the 6809's real registers.
//  They are imaginary 16-bit registers (R0..R31) living in the direct page
//  (default page 0 = 0-wait BRAM). Each occupies two DP bytes; the high byte is
//  at the lower address (6809 is big-endian). The real 6809 registers
//  (A/B/D/X/Y/U/S) are reserved and used only as fixed scratch inside the
//  per-operation lowering templates, so the 6809's register asymmetry
//  (D = the only ALU register, etc.) is invisible to allocation.
//
//===----------------------------------------------------------------------===//

class FR6809Reg<string n, list<string> alt = []> : Register<n> {
  let Namespace = "FR6809";
  let AltNames = alt;
}

// D = A(high):B(low) sub-register indices, shared by the imaginary registers.
def sub_hi : SubRegIndex<8, 8>;   // high byte (lower DP address)
def sub_lo : SubRegIndex<8, 0>;   // low byte

// 32-bit imaginary register = high(word):low(word) pair of 16-bit registers.
// Pointers are 32-bit flat physical addresses (datalayout p:32:8); the low word
// is the deref window offset, the high word feeds the MMR page select.
def sub_word_hi : SubRegIndex<16, 16>; // high 16 bits (lower DP address)
def sub_word_lo : SubRegIndex<16, 0>;  // low 16 bits  (window offset)

// The single low byte of a 32-bit register = low word, then its low byte.
// Naming the composed index lets a trunc-to-i8 pattern reach it with one
// EXTRACT_SUBREG (a nested EXTRACT_SUBREG of EXTRACT_SUBREG does not select).
def sub_lobyte : ComposedSubRegIndex<sub_word_lo, sub_lo>;

// 64-bit imaginary register = high(dword):low(dword) pair of 32-bit registers.
def sub_dword_hi : SubRegIndex<32, 32>; // high 32 bits (lower DP address)
def sub_dword_lo : SubRegIndex<32, 0>;  // low 32 bits

// 128-bit imaginary register = high(qword):low(qword) pair of 64-bit registers.
def sub_qword_hi : SubRegIndex<64, 64>; // high 64 bits (lower DP address)
def sub_qword_lo : SubRegIndex<64, 0>;  // low 64 bits

// Composed indices so a multi-level trunc (i64/i128 -> i16/i8, i128 -> i32)
// reaches the low word/byte/dword with a single EXTRACT_SUBREG.
def sub_dword_loword : ComposedSubRegIndex<sub_dword_lo, sub_word_lo>; // i64->i16
def sub_dword_lobyte : ComposedSubRegIndex<sub_dword_lo, sub_lobyte>;  // i64->i8
def sub_qword_lodword : ComposedSubRegIndex<sub_qword_lo, sub_dword_lo>;    // i128->i32
def sub_qword_loword  : ComposedSubRegIndex<sub_qword_lo, sub_dword_loword>;// i128->i16
def sub_qword_lobyte  : ComposedSubRegIndex<sub_qword_lo, sub_dword_lobyte>;// i128->i8

//===----------------------------------------------------------------------===//
//  Real 6809 registers (NOT allocatable -- reserved scratch / ABI only)
//===----------------------------------------------------------------------===//
def A  : FR6809Reg<"a">,  DwarfRegNum<[0]>;   // D high
def B  : FR6809Reg<"b">,  DwarfRegNum<[1]>;   // D low
def DP : FR6809Reg<"dp">, DwarfRegNum<[6]>;   // direct page
def CC : FR6809Reg<"cc">, DwarfRegNum<[7]>;   // condition codes

let SubRegIndices = [sub_hi, sub_lo], CoveredBySubRegs = 1 in
def D  : RegisterWithSubRegs<"d", [A, B]> { let Namespace = "FR6809"; }

def X  : FR6809Reg<"x">,  DwarfRegNum<[2]>;   // index
def Y  : FR6809Reg<"y">,  DwarfRegNum<[3]>;   // index
def U  : FR6809Reg<"u">,  DwarfRegNum<[4]>;   // user stack / index
def S  : FR6809Reg<"s">,  DwarfRegNum<[5]>;   // hardware stack pointer
def PC : FR6809Reg<"pc">, DwarfRegNum<[8]>;

// Phantom register modelling the far-window MMR page-mapping state.
//
//  The pointer-deref helpers (PTR* / __mmr_win) page the target 4 KB physical
//  block into the data far window (logical page 13 = $D000) with an MMRW. That
//  remap is real global machine state, but it lives outside the register model
//  (it is the MMR page-select latch, not a 6809 register). WIN reifies it so a
//  deref can DECLARE "I clobber the window" instead of relying on the linker's
//  $D000 reservation as an unmodelled convention. Like CC it is never in an
//  allocatable class and appears only in Defs/Uses: every PTR* Defs it; should
//  any future instruction read $D000 directly it must Use it, and the scheduler
//  will then serialise it after the deref that last paged the window.
def WIN : FR6809Reg<"win">, DwarfRegNum<[9]>;

//===----------------------------------------------------------------------===//
//  Imaginary register file R0..R31 (the allocatable VM registers)
//
//  HWEncoding carries the direct-page byte address of the register, used by the
//  instruction templates / printer to emit DP-direct operands (`<addr`).
//===----------------------------------------------------------------------===//
foreach Index = 0-31 in {
  def R#Index#_hi : FR6809Reg<"r"#Index#"h">,
      DwarfRegNum<[!add(16, !mul(Index, 3))]> {
    let HWEncoding{7-0} = !mul(Index, 2);        // high byte: even DP address
  }
  def R#Index#_lo : FR6809Reg<"r"#Index#"l">,
      DwarfRegNum<[!add(17, !mul(Index, 3))]> {
    let HWEncoding{7-0} = !add(!mul(Index, 2), 1); // low byte: odd DP address
  }
  let SubRegIndices = [sub_hi, sub_lo], CoveredBySubRegs = 1 in
  def R#Index : RegisterWithSubRegs<"r"#Index,
      [!cast<Register>("R"#Index#"_hi"), !cast<Register>("R"#Index#"_lo")]> {
    let Namespace = "FR6809";
    let HWEncoding{7-0} = !mul(Index, 2);        // 16-bit reg: base DP address
  }
}

//===----------------------------------------------------------------------===//
//  Imaginary 32-bit register file P0..P15 (pointer carriers).
//
//  P#i = R(2i):R(2i+1). Big-endian: the high word R(2i) sits at the lower DP
//  address, so HWEncoding (DP base byte address) = 4*i. The low word
//  (sub_word_lo) is the deref window offset; the high word feeds page select.
//===----------------------------------------------------------------------===//
foreach Index = 0-15 in {
  let SubRegIndices = [sub_word_hi, sub_word_lo], CoveredBySubRegs = 1 in
  def P#Index : RegisterWithSubRegs<"p"#Index,
      [!cast<Register>("R"#!mul(Index, 2)),
       !cast<Register>("R"#!add(!mul(Index, 2), 1))]> {
    let Namespace = "FR6809";
    let HWEncoding{7-0} = !mul(Index, 4);        // 32-bit reg: base DP address
  }
}

//===----------------------------------------------------------------------===//
//  Imaginary 64-bit register file Q0..Q7 (long / i64 carriers).
//
//  Q#i = P(2i):P(2i+1). Big-endian: the high dword P(2i) sits at the lower DP
//  address, so HWEncoding (DP base byte address) = 8*i. An i64 is eight
//  big-endian DP bytes; the wide templates reach them with `$qN+k`.
//===----------------------------------------------------------------------===//
foreach Index = 0-7 in {
  let SubRegIndices = [sub_dword_hi, sub_dword_lo], CoveredBySubRegs = 1 in
  def Q#Index : RegisterWithSubRegs<"q"#Index,
      [!cast<Register>("P"#!mul(Index, 2)),
       !cast<Register>("P"#!add(!mul(Index, 2), 1))]> {
    let Namespace = "FR6809";
    let HWEncoding{7-0} = !mul(Index, 8);        // 64-bit reg: base DP address
  }
}

//===----------------------------------------------------------------------===//
//  Extra 4-lane half vector registers V8..V29 (doremi-kintex SIMD, 2026-12-18).
//
//  Q0..Q7 overlap R0..R31 ($00-$3F), so a v4f16 loop with a dozen live vectors
//  spilled to the stack and reloaded 8 bytes before nearly every SIMD op
//  (sw/donut: the vector part was ~37% of a frame). The SIMD unit addresses the
//  first 512 bytes of the CPU's BRAM (VA/VB/VD = DP byte address / 2), and DP
//  $50-$FF is free ($40-$4F: runtime scratch -- MODBASE/SBASE/deref tag/FCNT;
//  a DP-direct operand is 8-bit, so nothing above $FF). Lay 22 more 8-byte
//  vector registers there. They are built from non-allocatable 16-bit words
//  XR0..XR87 (via 32-bit XP pairs, like Q = P:P = R:R:R:R) only so that copies
//  and spill expansion -- which walk a carrier's 16-bit sub-words in DP-address
//  order -- handle them on the same path. Not callee-saved (calls clobber them).
//===----------------------------------------------------------------------===//
foreach Index = 0-87 in {
  def XR#Index : FR6809Reg<"xr"#Index>, DwarfRegNum<[!add(200, Index)]> {
    let HWEncoding{7-0} = !add(80, !mul(Index, 2));   // $50 + 2i
  }
}
foreach Index = 0-43 in {
  let SubRegIndices = [sub_word_hi, sub_word_lo], CoveredBySubRegs = 1 in
  def XP#Index : RegisterWithSubRegs<"xp"#Index,
      [!cast<Register>("XR"#!mul(Index, 2)),
       !cast<Register>("XR"#!add(!mul(Index, 2), 1))]> {
    let Namespace = "FR6809";
    let HWEncoding{7-0} = !add(80, !mul(Index, 4));
  }
}
foreach Index = 8-29 in {
  let SubRegIndices = [sub_dword_hi, sub_dword_lo], CoveredBySubRegs = 1 in
  def V#Index : RegisterWithSubRegs<"v"#Index,
      [!cast<Register>("XP"#!mul(!add(Index, -8), 2)),
       !cast<Register>("XP"#!add(!mul(!add(Index, -8), 2), 1))]> {
    let Namespace = "FR6809";
    let HWEncoding{7-0} = !add(80, !mul(!add(Index, -8), 8));   // $50 + 8k
  }
}

//===----------------------------------------------------------------------===//
//  Imaginary 128-bit register file O0..O3 (i128 carriers).
//
//  O#i = Q(2i):Q(2i+1). Big-endian: the high qword Q(2i) sits at the lower DP
//  address, so HWEncoding (DP base byte address) = 16*i. An i128 is sixteen
//  big-endian DP bytes; the wide templates reach them with `$oN+k`.
//===----------------------------------------------------------------------===//
foreach Index = 0-3 in {
  let SubRegIndices = [sub_qword_hi, sub_qword_lo], CoveredBySubRegs = 1 in
  def O#Index : RegisterWithSubRegs<"o"#Index,
      [!cast<Register>("Q"#!mul(Index, 2)),
       !cast<Register>("Q"#!add(!mul(Index, 2), 1))]> {
    let Namespace = "FR6809";
    let HWEncoding{7-0} = !mul(Index, 16);       // 128-bit reg: base DP address
  }
}

//===----------------------------------------------------------------------===//
//  Register classes  (GR8/GR16 names kept for C++ compatibility)
//===----------------------------------------------------------------------===//
// 16-bit VM registers.
def GR16 : RegisterClass<"FR6809", [i16], 16, (sequence "R%u", 0, 31)>;
// Same physical imaginary registers, viewed as half (f16). A separate class
// (rather than adding f16 to GR16) keeps the i16 patterns' type inference
// unambiguous; copyPhysReg treats both as GR16 physical registers.
def FR16 : RegisterClass<"FR6809", [f16], 16, (sequence "R%u", 0, 31)>;

// 32-bit VM registers = pointer carriers (P0..P15, each a pair of GR16).
def GR32 : RegisterClass<"FR6809", [i32], 16, (sequence "P%u", 0, 15)>;

// 64-bit VM registers = long carriers (Q0..Q7, each a pair of GR32).
def GR64 : RegisterClass<"FR6809", [i64], 16, (sequence "Q%u", 0, 7)>;

// The same Q0..Q7, viewed as a 4-lane half vector (FeatureSIMD16). Like FR16
// over GR16: a separate class keeps the i64 patterns' types unambiguous;
// copies / spills treat it as GR64 storage.
def VR64 : RegisterClass<"FR6809", [v4f16], 16,
                         (add (sequence "V%u", 8, 29), (sequence "Q%u", 0, 7))>;   // V first (2026-12-18)
// The 16-bit words / 32-bit pairs under V8..V29: never allocated, only walked by copies and spill expansion.
def XW16 : RegisterClass<"FR6809", [i16], 16, (sequence "XR%u", 0, 87)> { let isAllocatable = 0; }
def XW32 : RegisterClass<"FR6809", [i32], 16, (sequence "XP%u", 0, 43)> { let isAllocatable = 0; }

// 128-bit VM registers = i128 carriers (O0..O3, each a pair of GR64).
def GR128 : RegisterClass<"FR6809", [i128], 16, (sequence "O%u", 0, 3)>;

// 8-bit VM registers = the high/low bytes of the 16-bit imaginary registers.
def GR8  : RegisterClass<"FR6809", [i8], 8,
             (add (sequence "R%u_lo", 0, 31),
                  (sequence "R%u_hi", 0, 31))>;

// Memory-operand base registers: the only registers that can appear as the
// base of a load/store are the real 6809 stack pointers S (always) and U
// (frame pointer, only in functions with variable-sized objects). Both are
// reserved, so this class is base-only and never allocatable. A base-less
// (direct/extended) memory operand uses $noreg instead, not a dummy register.
def MemBaseReg : RegisterClass<"FR6809", [i16], 16, (add S, U)> {
  let isAllocatable = 0;
}
