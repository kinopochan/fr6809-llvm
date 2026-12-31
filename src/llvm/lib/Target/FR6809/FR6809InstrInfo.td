//===-- FR6809InstrInfo.td - FR6809 Instruction defs -------*- tablegen -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This file describes the FR6809 instructions in TableGen format.
//
//===----------------------------------------------------------------------===//

include "FR6809InstrFormats.td"

//===----------------------------------------------------------------------===//
// Type Constraints.
//===----------------------------------------------------------------------===//
class SDTCisI8<int OpNum> : SDTCisVT<OpNum, i8>;
class SDTCisI16<int OpNum> : SDTCisVT<OpNum, i16>;

//===----------------------------------------------------------------------===//
// Type Profiles.
//===----------------------------------------------------------------------===//
def SDT_FR6809Call         : SDTypeProfile<0, -1, [SDTCisVT<0, iPTR>]>;
def SDT_FR6809CallSeqStart : SDCallSeqStart<[SDTCisVT<0, i16>,
                                             SDTCisVT<1, i16>]>;
def SDT_FR6809CallSeqEnd   : SDCallSeqEnd<[SDTCisVT<0, i16>, SDTCisVT<1, i16>]>;
def SDT_FR6809Wrapper      : SDTypeProfile<1, 1, [SDTCisSameAs<0, 1>,
                                                  SDTCisPtrTy<0>]>;
def SDT_FR6809Cmp          : SDTypeProfile<0, 2, [SDTCisSameAs<0, 1>]>;
def SDT_FR6809BrCC         : SDTypeProfile<0, 2, [SDTCisVT<0, OtherVT>,
                                                  SDTCisVT<1, i8>]>;
// Fused compare+branch: unlike FR6809cmp/FR6809brcc (separate glued nodes,
// which collapse to two independent MachineInstrs after isel -- nothing then
// stops post-RA spill-code insertion from putting a CC-clobbering reload
// between them), this is ONE node -> ONE pseudo MachineInstr all the way
// through register allocation, only splitting into the real cmp+branch pair
// in expandPostRAPseudo (see CMPBR16/CMPBR16i/CMPBR8/CMPBR8i below).
def SDT_FR6809CmpBr        : SDTypeProfile<0, 4, [SDTCisSameAs<0, 1>,
                                                  SDTCisVT<2, i8>,
                                                  SDTCisVT<3, OtherVT>]>;
def SDT_FR6809SelectCC     : SDTypeProfile<1, 3, [SDTCisSameAs<0, 1>,
                                                  SDTCisSameAs<1, 2>, 
                                                  SDTCisVT<3, i8>]>;
def SDT_FR6809DAdd         : SDTypeProfile<1, 2, [SDTCisSameAs<0, 1>,
                                                  SDTCisSameAs<0, 2>,
                                                  SDTCisInt<0>]>;
// BR_JT16: (jump-table-index i16, index i16). Both operands are 16-bit because
// the table travels with the code and holds 16-bit logical block addresses --
// intra-function branch targets always live in the currently-running logical
// window, never the 32-bit physical space (see LowerBR_JT).
def SDT_FR6809BrJT         : SDTypeProfile<0, 2, [SDTCisVT<0, i16>,
                                                  SDTCisVT<1, i16>]>;
// BRIND16: (target i16). Computed-goto / indirectbr through a code pointer.
// LLVM models the code pointer as i32, but the &&label targets are always
// basic blocks of the current function, reachable in the 16-bit logical PC
// window where it runs -- so we truncate to i16 and jump through X. The
// i32-ness is modelling noise we collapse (see LowerBRIND), like BR_JT16.
def SDT_FR6809BrInd16      : SDTypeProfile<0, 1, [SDTCisVT<0, i16>]>;
// ALLOCA: (byte-size i16) -> (pointer i32). Adjusts the hw stack S.
def SDT_FR6809Alloca       : SDTypeProfile<1, 1, [SDTCisVT<0, i32>,
                                                  SDTCisVT<1, i16>]>;

//===----------------------------------------------------------------------===//
// FR6809 Specific Node Definitions.
//===----------------------------------------------------------------------===//
def FR6809retglue  : SDNode<"FR6809ISD::RET_GLUE", SDTNone,
                       [SDNPHasChain, SDNPOptInGlue, SDNPVariadic]>;
def FR6809retiglue : SDNode<"FR6809ISD::RETI_GLUE", SDTNone,
                       [SDNPHasChain, SDNPOptInGlue, SDNPVariadic]>;

// Single-step shift nodes emitted by LowerShifts; they select to the
// direct-page VM shift templates (RLA->SHL1vm, RRCL->LSR1vm, RRA->ASR1vm).
def FR6809rra     : SDNode<"FR6809ISD::RRA", SDTIntUnaryOp, []>;
def FR6809rla     : SDNode<"FR6809ISD::RLA", SDTIntUnaryOp, []>;
def FR6809rrcl    : SDNode<"FR6809ISD::RRCL", SDTIntUnaryOp, []>;
// Whole-byte shifts (LowerShifts splits a constant shift into k bytes + the
// remaining 0-7 single-bit steps). Operand 2 = k (bytes). Expanded after RA
// into DP byte / word copies plus a zero (or sign) fill (expandPostRAPseudo).
def SDT_FR6809BShift : SDTypeProfile<1, 2, [SDTCisInt<0>, SDTCisSameAs<0, 1>,
                                            SDTCisVT<2, i8>]>;
def FR6809bshl : SDNode<"FR6809ISD::BSHL", SDT_FR6809BShift>;
def FR6809bsrl : SDNode<"FR6809ISD::BSRL", SDT_FR6809BShift>;
def FR6809bsra : SDNode<"FR6809ISD::BSRA", SDT_FR6809BShift>;
// 16-bit shift by a constant 1-7 done in D (LowerShifts, 2026-12-18): ldd, k x (aslb/rola), std.
// A D-register step is 2+2 cycles; the DP single-step template did asl <x+1 / rol <x (6+6) per bit.
def FR6809shlk : SDNode<"FR6809ISD::SHLK", SDT_FR6809BShift>;
def FR6809srlk : SDNode<"FR6809ISD::SRLK", SDT_FR6809BShift>;
def FR6809srak : SDNode<"FR6809ISD::SRAK", SDT_FR6809BShift>;

def FR6809call    : SDNode<"FR6809ISD::CALL", SDT_FR6809Call,
                     [SDNPHasChain, SDNPOutGlue, SDNPOptInGlue, SDNPVariadic]>;
def FR6809callseq_start :
                 SDNode<"ISD::CALLSEQ_START", SDT_FR6809CallSeqStart,
                        [SDNPHasChain, SDNPOutGlue]>;
def FR6809callseq_end :
                 SDNode<"ISD::CALLSEQ_END",   SDT_FR6809CallSeqEnd,
                        [SDNPHasChain, SDNPOptInGlue, SDNPOutGlue]>;
def FR6809Wrapper : SDNode<"FR6809ISD::Wrapper", SDT_FR6809Wrapper>;
// (low, high) -> i128, used to materialise an i128 constant from two i64 halves
// (see LowerConstantI128). This is a *target* opcode, NOT the generic
// ISD::BUILD_PAIR: the generic combiner folds BUILD_PAIR(const, const) back into
// an i128 ISD::Constant, which LowerConstantI128 (Custom) re-expands -- an
// infinite legalize/combine loop that hung any i128 binop with a constant
// operand. A target node is opaque to that fold.
def SDT_FR6809BuildPair : SDTypeProfile<1, 2,
                            [SDTCisVT<0, i128>, SDTCisVT<1, i64>,
                             SDTCisVT<2, i64>]>;
def fr6809_buildpair : SDNode<"FR6809ISD::BUILDPAIR128", SDT_FR6809BuildPair>;
def FR6809cmp     : SDNode<"FR6809ISD::CMP", SDT_FR6809Cmp, [SDNPOutGlue]>;
// i32 compares (2026-12-19): CMP32 leaves C and N^V for < / >= (signed and unsigned), CMP32Z leaves Z for == / !=.
def FR6809cmp32   : SDNode<"FR6809ISD::CMP32", SDT_FR6809Cmp, [SDNPOutGlue]>;
def FR6809cmp32z  : SDNode<"FR6809ISD::CMP32Z", SDT_FR6809Cmp, [SDNPOutGlue]>;
def FR6809cmp64   : SDNode<"FR6809ISD::CMP64", SDT_FR6809Cmp, [SDNPOutGlue]>;     // orderings only (2026-12-21)
// Bits of a wide value as a zero-extended i16 (2026-12-21): the byte (BFXB) or the two bytes (BFXW) at DP offset
// op1, shifted right by op2 (0-7), and op3. WEX: the word at byte offset op1.
def SDT_FR6809BFX : SDTypeProfile<1, 4, [SDTCisVT<0, i16>, SDTCisInt<1>, SDTCisVT<2, i32>, SDTCisVT<3, i8>,
                                         SDTCisVT<4, i16>]>;
def SDT_FR6809WEX : SDTypeProfile<1, 2, [SDTCisVT<0, i16>, SDTCisInt<1>, SDTCisVT<2, i32>]>;
def FR6809bfxb : SDNode<"FR6809ISD::BFXB", SDT_FR6809BFX>;
def FR6809bfxw : SDNode<"FR6809ISD::BFXW", SDT_FR6809BFX>;
def FR6809wex  : SDNode<"FR6809ISD::WEX", SDT_FR6809WEX>;
// Multiply by a constant 1-255 with the 8x8 mul: MULKB = (i16) low byte of op0 x C, MULKU = (i32) u16 x C,
// MULKL = same width in and out (i16, i32). MULBB = (i16) low byte x low byte.
def SDT_FR6809MULKB : SDTypeProfile<1, 2, [SDTCisVT<0, i16>, SDTCisVT<1, i16>, SDTCisVT<2, i16>]>;
def SDT_FR6809MULKU : SDTypeProfile<1, 2, [SDTCisVT<0, i32>, SDTCisVT<1, i16>, SDTCisVT<2, i16>]>;
def SDT_FR6809MULKL : SDTypeProfile<1, 2, [SDTCisInt<0>, SDTCisSameAs<0, 1>, SDTCisVT<2, i16>]>;
def FR6809mulkb : SDNode<"FR6809ISD::MULKB", SDT_FR6809MULKB>;
def FR6809mulku : SDNode<"FR6809ISD::MULKU", SDT_FR6809MULKU>;
def FR6809mulkl : SDNode<"FR6809ISD::MULKL", SDT_FR6809MULKL>;
def FR6809mulbb : SDNode<"FR6809ISD::MULBB", SDT_FR6809MULKB>;
def FR6809brcc    : SDNode<"FR6809ISD::BR_CC", SDT_FR6809BrCC,
                            [SDNPHasChain, SDNPInGlue]>;
def FR6809cmpbr   : SDNode<"FR6809ISD::CMPBR", SDT_FR6809CmpBr,
                            [SDNPHasChain]>;
def FR6809selectcc: SDNode<"FR6809ISD::SELECT_CC", SDT_FR6809SelectCC,
                            [SDNPInGlue]>;
def FR6809dadd    : SDNode<"FR6809ISD::DADD", SDT_FR6809DAdd, []>;
def FR6809brjt    : SDNode<"FR6809ISD::BR_JT16", SDT_FR6809BrJT,
                            [SDNPHasChain]>;
def FR6809brind16 : SDNode<"FR6809ISD::BRIND16", SDT_FR6809BrInd16,
                            [SDNPHasChain]>;
def FR6809alloca  : SDNode<"FR6809ISD::ALLOCA", SDT_FR6809Alloca,
                            [SDNPHasChain, SDNPSideEffect]>;

//===----------------------------------------------------------------------===//
// FR6809 Operand Definitions.
//===----------------------------------------------------------------------===//

def MemAsmOperand : AsmOperandClass {
  let Name = "Mem";
}

// Address operands
// A memory operand is (base, disp). The base is either a stack pointer (S/U,
// the MemBaseReg class) for n,S / n,U addressing, or $noreg for a base-less
// direct/extended address (the disp then carries the symbol/absolute value).
def memsrc : Operand<i16> {
  let PrintMethod = "printSrcMemOperand";
  let MIOperandInfo = (ops MemBaseReg, i16imm);
  let ParserMatchClass = MemAsmOperand;
  let EncoderMethod = "getMemOpValue";
  let DecoderMethod = "DecodeMemOperand";
}

def memdst : Operand<i16> {
  let PrintMethod = "printSrcMemOperand";
  let MIOperandInfo = (ops MemBaseReg, i16imm);
  let ParserMatchClass = MemAsmOperand;
  let EncoderMethod = "getMemOpValue";
  let DecoderMethod = "DecodeMemOperand";
}

// (The MSP430 register-indirect / post-increment operands indreg/postreg are
//  gone with the addressing modes that used them.)

// Short jump targets have OtherVT type and are printed as pcrel imm values.
def jmptarget : Operand<OtherVT> {
  let PrintMethod = "printPCRelImmOperand";
  let EncoderMethod = "getPCRelImmOpValue";
}

// Jump-table base address operand. After MCInstLower it is a bare symbol
// (.LJTI<fn>_<idx>); the `#` in the AsmString supplies the immediate prefix, so
// `ldx #$jt` loads the 16-bit logical table address.
def jtimm : Operand<i16> { let PrintMethod = "printCallTarget"; }

// Operand for printing out a condition code.
def cc : Operand<i8> {
  let PrintMethod = "printCCOperand";
  let EncoderMethod = "getCCOpValue";
}

//===---------------------------------------------------------------------===//
// VM register access. The imaginary registers live in the direct page; these
// operands print an imaginary register as a 6809 direct-page address `<addr`.
//===---------------------------------------------------------------------===//
def DPReg16 : RegisterOperand<GR16> { let PrintMethod = "printDPReg"; }
def DPReg8  : RegisterOperand<GR8>  { let PrintMethod = "printDPReg"; }

// A 32-bit pointer carrier printed as an immediate equal to its base DP byte
// address (`#dpaddr`): the deref helpers receive the pointer's DP address in X.
def PtrImm  : RegisterOperand<GR32> { let PrintMethod = "printPtrAddrImm"; }

// A physical-address immediate printed parenthesised (`#(expr)`) so SETptrPhys
// can slice `__phys_<sym>(+off)` with `/65536` and `&65535` regardless of a
// folded offset.
def PhysImm : Operand<i32> { let PrintMethod = "printPhysImm"; }

// A 32-bit value printed as its base direct-page address (`<dpaddr`). The wide
// VM templates address the four bytes with `$rN`, `$rN+1`, `$rN+2`, `$rN+3`
// (the assembler evaluates `<base+k` as a direct-page expression).
def DPReg32 : RegisterOperand<GR32> { let PrintMethod = "printDPReg"; }

// A 64-bit value printed as its base direct-page address (`<dpaddr`). The wide
// VM templates address the eight bytes with `$qN` .. `$qN+7`.
def DPReg64 : RegisterOperand<GR64> { let PrintMethod = "printDPReg"; }

// A 128-bit value printed as its base direct-page address; templates address
// the sixteen bytes with `$oN` .. `$oN+15`.
def DPReg128 : RegisterOperand<GR128> { let PrintMethod = "printDPReg"; }

// Move a value between the real accumulator (D/B, used as fixed scratch) and an
// imaginary register's DP slot. These are the building blocks of copyPhysReg /
// the per-operation lowering templates of the VM.
// NB: the real 6809 ldd/std/ldb/stb all set N/Z and clear V, so every one of
// these clobbers CC. They MUST declare Defs=[CC]; otherwise the scheduler /
// register allocator may place a copy (built from these) between a compare and
// its conditional branch, silently destroying the live flags (a loop-carried
// copy at a loop latch is the classic trigger -> wrong branch / infinite loop).
let Defs = [D, CC] in
def LDDdp : Pseudo<(outs), (ins DPReg16:$src), "ldd\t$src", []>;
// std/stb WRITE their DP slot, so $dst is a def (value comes from D/B as an
// implicit Use). Declaring it as an input made the allocator think the slot
// was read, not written -> it could reuse/clobber it (verify: "undefined
// physical register"). LDDdp/LDBdp genuinely READ $src, so those stay uses.
let Uses = [D], Defs = [CC] in
def STDdp : Pseudo<(outs DPReg16:$dst), (ins), "std\t$dst", []>;
let Defs = [B, CC] in
def LDBdp : Pseudo<(outs), (ins DPReg8:$src),  "ldb\t$src", []>;
let Uses = [B], Defs = [CC] in
def STBdp : Pseudo<(outs DPReg8:$dst), (ins), "stb\t$dst", []>;

// Copy the condition-code register into an imaginary register's DP slot (low
// byte = CC, high byte = 0). Used by copyPhysReg when a compare's boolean is
// materialised from CC (the SETCC "Convert" path). `tfr cc,b` reads CC.
// Reads CC (the value being captured) and clobbers it (clra/std set N/Z/V).
let Defs = [D, CC], Uses = [CC], isCodeGenOnly = 1 in
def CCtoDP : Pseudo<(outs DPReg16:$dst), (ins),
                    "tfr\tcc,b\n\tclra\n\tstd\t$dst", []>;

// Save / restore the condition codes on the hardware stack. A register copy
// (ldd/std ...) clobbers CC, so when copyPhysReg has to insert one where CC is
// still live -- e.g. a loop-carried copy that PHI elimination places between a
// compare and its conditional branch -- it brackets the copy with these to
// preserve the flags. (puls cc redefines CC with the saved value.)
let Defs = [S], Uses = [S, CC], isCodeGenOnly = 1 in
def PSHScc : Pseudo<(outs), (ins), "pshs\tcc", []>;
let Defs = [S, CC], Uses = [S], isCodeGenOnly = 1 in
def PULScc : Pseudo<(outs), (ins), "puls\tcc", []>;

// (The MSP430 constant-generator immediates cg8imm/cg16imm are gone with the
//  constant-generator instruction forms that used them.)

//===----------------------------------------------------------------------===//
// FR6809 Complex Pattern Definitions.
//===----------------------------------------------------------------------===//

def addr : ComplexPattern<iPTR, 2, "SelectAddr", [], []>;

//===----------------------------------------------------------------------===//
// Pattern Fragments
def zextloadi16i8 : PatFrag<(ops node:$ptr), (i16 (zextloadi8 node:$ptr))>;
def  extloadi16i8 : PatFrag<(ops node:$ptr), (i16 ( extloadi8 node:$ptr))>;
def bic : PatFrag<(ops node:$lhs, node:$rhs), (and node:$lhs, (not node:$rhs))>;
// The BIT instructions test (X & mask) == 0 in one MSP430-style op, but there
// is no 16-bit AND on the 6809 and their AsmStrings are MSP430 syntax. Disable
// the peephole (predicate always false) so an and-test goes through the normal
// 6809 `and` + `cmp` VM templates instead. Speed is a non-goal; correctness and
// staying in real 6809 instructions are the point.
def and_su : PatFrag<(ops node:$lhs, node:$rhs), (and node:$lhs, node:$rhs), [{
  return false;
}]>;
//===----------------------------------------------------------------------===//
// Instruction list..

// ADJCALLSTACKDOWN/UP implicitly use/def S because they may be expanded into
// a stack adjustment and the codegen must know that they may modify the stack
// pointer before prolog-epilog rewriting occurs.
// Pessimistically assume ADJCALLSTACKDOWN / ADJCALLSTACKUP will become
// sub / add which can clobber CC.
let isCodeGenOnly = 1, Defs = [S, CC], Uses = [S] in {
def ADJCALLSTACKDOWN : Pseudo<(outs), (ins i16imm:$amt1, i16imm:$amt2),
                              "#ADJCALLSTACKDOWN $amt1 $amt2",
                              [(FR6809callseq_start timm:$amt1, timm:$amt2)]>;
def ADJCALLSTACKUP   : Pseudo<(outs), (ins i16imm:$amt1, i16imm:$amt2),
                              "#ADJCALLSTACKUP $amt1 $amt2",
                              [(FR6809callseq_end timm:$amt1, timm:$amt2)]>;
}

let isCodeGenOnly = 1, Defs = [CC], Uses = [S] in {
def ADDframe : Pseudo<(outs GR16:$dst), (ins i16imm:$base, i16imm:$offset),
                      "# ADDframe PSEUDO", []>;
}

let isCodeGenOnly = 1, usesCustomInserter = 1 in {
  let Uses = [CC] in {
  def Select8  : Pseudo<(outs GR8:$dst), (ins GR8:$src, GR8:$src2, i8imm:$cc),
                        "# Select8 PSEUDO",
                        [(set GR8:$dst,
                          (FR6809selectcc GR8:$src, GR8:$src2, imm:$cc))]>;
  def Select16 : Pseudo<(outs GR16:$dst), (ins GR16:$src, GR16:$src2, i8imm:$cc),
                        "# Select16 PSEUDO",
                        [(set GR16:$dst,
                          (FR6809selectcc GR16:$src, GR16:$src2, imm:$cc))]>;
  def Select32 : Pseudo<(outs GR32:$dst), (ins GR32:$src, GR32:$src2, i8imm:$cc),
                        "# Select32 PSEUDO",
                        [(set GR32:$dst,
                          (FR6809selectcc GR32:$src, GR32:$src2, imm:$cc))]>;
  def Select64 : Pseudo<(outs GR64:$dst), (ins GR64:$src, GR64:$src2, i8imm:$cc),
                        "# Select64 PSEUDO",
                        [(set GR64:$dst,
                          (FR6809selectcc GR64:$src, GR64:$src2, imm:$cc))]>;
  def Select128 : Pseudo<(outs GR128:$dst), (ins GR128:$src, GR128:$src2, i8imm:$cc),
                        "# Select128 PSEUDO",
                        [(set GR128:$dst,
                          (FR6809selectcc GR128:$src, GR128:$src2, imm:$cc))]>;
  }
  let Defs = [CC] in {
  // Variable-count 128-bit shifts: the inserter loops the single-step template (8-64 bits: Shl8 ... Sra64 below).
  def Shl128   : Pseudo<(outs GR128:$dst), (ins GR128:$src, GR8:$cnt),
                        "# Shl128 PSEUDO",
                        [(set GR128:$dst, (shl GR128:$src, GR8:$cnt))]>;
  def Sra128   : Pseudo<(outs GR128:$dst), (ins GR128:$src, GR8:$cnt),
                        "# Sra128 PSEUDO",
                        [(set GR128:$dst, (sra GR128:$src, GR8:$cnt))]>;
  def Srl128   : Pseudo<(outs GR128:$dst), (ins GR128:$src, GR8:$cnt),
                        "# Srl128 PSEUDO",
                        [(set GR128:$dst, (srl GR128:$src, GR8:$cnt))]>;
  }
}

//===----------------------------------------------------------------------===//
//  Control Flow Instructions...
//

let isReturn = 1, isTerminator = 1, isBarrier = 1 in {
  def RET  : IForm16<0b0100, DstReg, SrcPostInc, 2,
                     (outs), (ins), "rts",  [(FR6809retglue)]> {
    let DecoderNamespace = "Delta";
    let rs = 1;
    let rd = 0;
  }
  def RETI : IIForm16<0b110, SrcReg, 2,
                      (outs), (ins), "rti", [(FR6809retiglue)]> {
    let rs = 0;
  }
}

let isBranch = 1, isTerminator = 1 in {

// FIXME: expand opcode & cond field for branches!

// Direct branch
let isBarrier = 1 in {
  // Short branch
  def JMP : CJForm<(outs), (ins jmptarget:$dst),
                   "lbra\t$dst",
                   [(br bb:$dst)]> {
    let cond = 0b111;
  }
  // Computed goto (indirectbr) through a code pointer. The i32 target is
  // truncated to i16 in LowerBRIND (the &&label targets always live in the
  // current function's 16-bit logical window), then loaded into X and jumped
  // through -- a native 6809 indexed jump, no MMR paging, no PIC. Same idea as
  // BR_JT16; replaces the MSP430-heritage `br` Bi/Br/Bm (invalid 6809).
  // ldx clobbers N/Z/V, so this clobbers CC (see the LDDdp note). Declare it.
  let isIndirectBranch = 1, isCodeGenOnly = 1, Defs = [X, CC] in
  def BRIND16 : Pseudo<(outs), (ins DPReg16:$tgt),
      "ldx\t$tgt\n\tjmp\t,x", []>;

  // Switch dispatch through a jump table. The table holds 2-byte logical block
  // addresses and rides along with the code (resident at its link address, or
  // copied into the $9xxx code window for a far function), so the dispatch is a
  // native 16-bit indexed-indirect jump -- no MMR paging, no PIC. D = index*2,
  // X = table base, `jmp [d,x]` reads *(table + index*2) and jumps there.
  let isBranch = 1, isTerminator = 1, isIndirectBranch = 1,
      isCodeGenOnly = 1, Defs = [D, X, CC] in
  def BR_JT16 : Pseudo<(outs), (ins jtimm:$jt, DPReg16:$idx),
      "ldd\t$idx\n\tlslb\n\trola\n\tldx\t#$jt\n\tjmp\t[d,x]", []>;
}

// Conditional branches
let Uses = [CC] in
  def JCC : CJForm<(outs), (ins jmptarget:$dst, cc:$cond),
                   "lb$cond\t$dst",
                   [(FR6809brcc bb:$dst, imm:$cond)]>;
} // isBranch, isTerminator

def : Pat<(FR6809brjt tjumptable:$jt, GR16:$idx),
          (BR_JT16 tjumptable:$jt, GR16:$idx)>;

def : Pat<(FR6809brind16 GR16:$tgt), (BRIND16 GR16:$tgt)>;

//===----------------------------------------------------------------------===//
//  Call Instructions...
//
// All calls clobber the non-callee saved registers. S is marked as
// a use to prevent stack-pointer assignments that appear immediately
// before calls from potentially appearing dead. Uses for argument
// registers are added manually.
// 6809 caller-saved registers clobbered across a call: D and X scratch plus
// the condition codes. Y and U are callee-saved.
// A call target: a 16-bit resident code address, printed as a bare symbol /
// address (the iPTR symbol is narrowed to the jsr operand at print time).
def calltarget : Operand<i32> { let PrintMethod = "printCallTarget"; }

let isCall = 1,
    Defs = [D, X, CC],
    Uses = [S] in {
  // jsr to a named function / absolute address.
  def JSRi  : Pseudo<(outs), (ins calltarget:$dst), "jsr\t$dst", []>;
  // jsr to an address held in an imaginary register (read into X first).
  let isCodeGenOnly = 1 in
  def JSRr  : Pseudo<(outs), (ins DPReg16:$rs), "ldx\t$rs\n\tjsr\t,x", []>;
  // Indirect call through a 32-bit physical function pointer. A function
  // pointer's residency is a runtime property (the code analog of a data
  // pointer), so we hand the pointer's DP address to the runtime trampoline,
  // which dispatches resident (direct jsr) vs far (code-window paging). The
  // helper preserves Y, so this stays within the Defs = [D, X, CC] footprint.
  let isCodeGenOnly = 1 in
  def JSRind32 : Pseudo<(outs), (ins PtrImm:$addr),
                        "ldx\t$addr\n\tjsr\t__farcall_indirect", []>;
}
def : Pat<(FR6809call (i32 tglobaladdr:$dst)),  (JSRi tglobaladdr:$dst)>;
def : Pat<(FR6809call (i32 texternalsym:$dst)), (JSRi texternalsym:$dst)>;
def : Pat<(FR6809call GR16:$rs),                (JSRr GR16:$rs)>;
// A constant code pointer is not a resident 16-bit jsr target -- its residency
// is unknown, so it materialises into a GR32 and goes through the indirect
// trampoline (mirrors the data side rejecting bare constant addresses).
def : Pat<(FR6809call GR32:$rs),                (JSRind32 GR32:$rs)>;

//===----------------------------------------------------------------------===//
//  Miscellaneous Instructions...
//
// (The MSP430-heritage push/pop -- POP16r/PUSH8r/PUSH16r/PUSH16c/PUSH16i,
//  which printed the invalid `push`/`pop` mnemonics -- are gone: the VM never
//  pushes imaginary registers, callee-saved spills go through stack slots, and
//  the frame pointer uses pshs u / puls u, S adjustment uses leas.)

// 6809 stack-pointer adjustment: S += signed offset, the native idiom for
// allocating/freeing a frame (`leas -N,s` / `leas N,s`). Used by frame
// lowering; unlike the MSP430 add/sub it does not touch CC.
def soff : Operand<i16> { let PrintMethod = "printStackOffset"; }
let Defs = [S], Uses = [S], hasSideEffects = 0 in
def LEASi : Pseudo<(outs), (ins soff:$off), "leas\t$off,s", []>;

// Materialize the address of a stack slot (S + offset) into a direct-page
// imaginary register, S-relative (no frame pointer). eliminateFrameIndex
// rewrites ADDframe to this once the offset is resolved. `leax off,s` computes
// the 16-bit address in one instruction; stx writes it to the DP reg.
// leax sets Z and stx sets N/Z/V, so this clobbers CC -- declare it (see the
// LDDdp note) lest a &local materialisation land between a compare and branch.
let Defs = [X, CC], Uses = [S], isCodeGenOnly = 1 in
def LEAframe : Pseudo<(outs DPReg16:$dst), (ins soff:$off),
                      "leax\t$off,s\n\tstx\t$dst", []>;

// Frame-pointer support (the U register), used only for functions with
// variable-sized stack objects (dynamic alloca / VLAs). The 6809 idioms are
// pshs/puls (save/restore the caller's U) and tfr (set up / tear down the
// frame base); none of these touch CC. Replaces the MSP430-heritage
// push/pop/mov that frame lowering used to emit.
let Defs = [S], Uses = [S, U], hasSideEffects = 0 in
def PSHSu : Pseudo<(outs), (ins), "pshs\tu", []>;   // save caller's U
let Defs = [S, U], Uses = [S], hasSideEffects = 0 in
def PULSu : Pseudo<(outs), (ins), "puls\tu", []>;   // restore caller's U
let Defs = [U], Uses = [S], hasSideEffects = 0 in
def TFRSU : Pseudo<(outs), (ins), "tfr\ts,u", []>;  // U = S (frame base)
let Defs = [S], Uses = [U], hasSideEffects = 0 in
def TFRUS : Pseudo<(outs), (ins), "tfr\tu,s", []>;  // S = U (tear down)

// &local materialisation against the frame pointer (U-relative), for the
// hasFP case -- the U analogue of LEAframe. leax sets Z, stx sets N/Z/V.
let Defs = [X, CC], Uses = [U], isCodeGenOnly = 1 in
def LEAframeU : Pseudo<(outs DPReg16:$dst), (ins soff:$off),
                       "leax\t$off,u\n\tstx\t$dst", []>;

// Dynamic stack allocation (alloca / VLA). Subtract the (already aligned) byte
// size from the hardware stack S and return the new top as a 32-bit physical
// pointer = SBASE (DP $44-$47, the physical address of logical page 0, set up by
// crt0 / rt_smp via rt_sbase.inc) + S -- the same as an &local (FRAMEPTRto32).
// It used to zero-extend S (the old doremi identity-mapped page 0), which on
// doremi-kintex pointed into DDR3 block 0, shared by every CPU (sw/smp,
// 2026-12-18). Custom-lowered from ISD::DYNAMIC_STACKALLOC.
let Defs = [S, D, CC], Uses = [S], isCodeGenOnly = 1 in
def ALLOCA : Pseudo<(outs DPReg32:$dst), (ins DPReg16:$size),
   "tfr\ts,d\n\tsubd\t$size\n\ttfr\td,s\n\taddd\t<$$46\n\tstd\t$dst+2\n\t"
   "ldd\t<$$44\n\tadcb\t#0\n\tadca\t#0\n\tstd\t$dst", []>;
def : Pat<(FR6809alloca GR16:$size), (ALLOCA GR16:$size)>;

// S <- a DP word (stackrestore: the end of a VLA's scope). Leaves CC alone, as a copy has to.
let Defs = [S, D, X], isCodeGenOnly = 1 in
def DPtoS : Pseudo<(outs), (ins DPReg16:$src),
   "tfr\tcc,a\n\tldx\t$src\n\ttfr\tx,s\n\ttfr\ta,cc", []>;

//===----------------------------------------------------------------------===//
// Move Instructions
// (Register-register moves are realised by copyPhysReg via the LDDdp/STDdp
//  building blocks, not a `mov` instruction; the MSP430 MOV8rr/MOV16rr are gone.)

// VM materialization of an immediate into an imaginary register: load the
// constant into the accumulator scratch, then store it to the DP slot.
let isReMaterializable = 1, isAsCheapAsAMove = 1, isCodeGenOnly = 1 in {
let Defs = [B, CC] in
def SETimm8  : Pseudo<(outs DPReg8:$rd), (ins i8imm:$imm),
                      "ldb\t$imm\n\tstb\t$rd", []>;
let Defs = [D, CC] in
def SETimm16 : Pseudo<(outs DPReg16:$rd), (ins i16imm:$imm),
                      "ldd\t$imm\n\tstd\t$rd", []>;
}
def : Pat<(i8  imm:$imm), (SETimm8  imm:$imm)>;
def : Pat<(i16 imm:$imm), (SETimm16 imm:$imm)>;

// Frame load into an imaginary register: load the stack slot into the
// accumulator scratch, then store it to the destination DP slot.
// (`addr` only matches FrameIndex now -- GlobalAddress is rejected so that
// all global accesses go through SETptrPhys + PTRLD/PTRST.)
let canFoldAsLoad = 1, isReMaterializable = 1, isCodeGenOnly = 1 in {
let Defs = [B, CC] in
def MOV8rm  : I8rm<0b0100,
                   (outs DPReg8:$rd), (ins memsrc:$src),
                   "ldb\t$src\n\tstb\t$rd", []>;
let Defs = [D, CC] in
def MOV16rm : I16rm<0b0100,
                    (outs DPReg16:$rd), (ins memsrc:$src),
                    "ldd\t$src\n\tstd\t$rd", []>;
}
def : Pat<(i8  (load addr:$src)), (MOV8rm  addr:$src)>;
def : Pat<(i16 (load addr:$src)), (MOV16rm addr:$src)>;

// (The MSP430 register-indexed / post-increment moves MOV8rn/MOV16rn/MOV8rp/
//  MOV16rp -- `mov {rs,rd}` with indexed/auto-inc addressing -- are gone: this
//  VM has no register-indirect addressing mode; every pointer deref goes
//  through the paging helper or resident addressing.)

// (MSP430 had `zext def8 -> SUBREG_TO_REG` here: "any 8-bit op zero-extends to
//  16 bits". That is false on this VM -- an 8-bit def is a single `stb` into the
//  low DP byte and leaves the high byte as it was. Removed 2026-11-23: a u8
//  `r = 0` merged into a phi, then `r != 0` compared as `ldd <hi:lo; cmpd #0`
//  with a stale high byte (doremi-kintex sw/fattest). zext i8 -> i16 now always
//  goes through ZEXrr16 (ldb / clra / std) below.)

// (The MSP430 constant-generator store-immediate MOV8mc/MOV16mc -- `mov.b
//  #imm,dst` -- is removed: it was a constant-generator efficiency trick and a
//  leak of the MSP430 model. The general MOV8mi/MOV16mi below (ldb/std) handle
//  every immediate.)

let Defs = [B, CC], isCodeGenOnly = 1 in
def MOV8mi  : I8mi<0b0100,
                   (outs), (ins memdst:$dst, i8imm:$imm),
                   "ldb\t$imm\n\tstb\t$dst",
                   [(store (i8 imm:$imm), addr:$dst)]>;
let Defs = [D, CC], isCodeGenOnly = 1 in
def MOV16mi : I16mi<0b0100,
                    (outs), (ins memdst:$dst, i16imm:$imm),
                    "ldd\t$imm\n\tstd\t$dst",
                    [(store (i16 imm:$imm), addr:$dst)]>;

// Frame / resident store of an imaginary register: load the source DP slot into
// the accumulator scratch, then store it to the stack slot / resident address.
let Defs = [B, CC], isCodeGenOnly = 1 in
def MOV8mr  : I8mr<0b0100,
                   (outs), (ins memdst:$dst, DPReg8:$rs),
                   "ldb\t$rs\n\tstb\t$dst", []>;
let Defs = [D, CC], isCodeGenOnly = 1 in
def MOV16mr : I16mr<0b0100,
                    (outs), (ins memdst:$dst, DPReg16:$rs),
                    "ldd\t$rs\n\tstd\t$dst", []>;
def : Pat<(store GR8:$rs,  addr:$dst), (MOV8mr  addr:$dst, GR8:$rs)>;
def : Pat<(store GR16:$rs, addr:$dst), (MOV16mr addr:$dst, GR16:$rs)>;

// half (f16) rides the same imaginary registers as i16 (FR16 == GR16 physical),
// so its loads/stores/constants reuse the 16-bit moves; COPY_TO_REGCLASS bridges
// the FR16/GR16 views (a no-op copy on the shared register) and bitcast i16<->f16
// is free.
def : Pat<(f16 (load addr:$src)),
          (COPY_TO_REGCLASS (MOV16rm addr:$src), FR16)>;
def : Pat<(store FR16:$rs, addr:$dst),
          (MOV16mr addr:$dst, (COPY_TO_REGCLASS FR16:$rs, GR16))>;
def : Pat<(f16 (bitconvert GR16:$x)), (COPY_TO_REGCLASS GR16:$x, FR16)>;
def : Pat<(i16 (bitconvert FR16:$x)), (COPY_TO_REGCLASS FR16:$x, GR16)>;
// A half constant = its 16-bit IEEE pattern materialised into an imaginary
// register (done at isel, not via a bitcast of an i16 Constant, which the DAG
// combiner would just fold back into a ConstantFP).
def fp16bits : SDNodeXForm<fpimm, [{
  uint64_t B = N->getValueAPF().bitcastToAPInt().getZExtValue() & 0xFFFF;
  return CurDAG->getTargetConstant(B, SDLoc(N), MVT::i16);
}]>;
def : Pat<(f16 fpimm:$v),
          (COPY_TO_REGCLASS (SETimm16 (i16 (fp16bits $v))), FR16)>;

let Defs = [B, CC], isCodeGenOnly = 1 in
def MOV8mm  : I8mm<0b0100,
                   (outs), (ins memdst:$dst, memsrc:$src),
                   "ldb\t$src\n\tstb\t$dst",
                   [(store (i8 (load addr:$src)), addr:$dst)]>;
let Defs = [D, CC], isCodeGenOnly = 1 in
def MOV16mm : I16mm<0b0100,
                    (outs), (ins memdst:$dst, memsrc:$src),
                    "ldd\t$src\n\tstd\t$dst",
                    [(store (i16 (load addr:$src)), addr:$dst)]>;


//===---------------------------------------------------------------------===//
// VM arithmetic templates. Each operation loads its operands from the DP slots
// of the imaginary registers into the real accumulator scratch (D for 16-bit,
// B for 8-bit), performs the 6809 operation, and stores the result back to the
// destination DP slot. (D/B/CC are never live across instructions.)
//===---------------------------------------------------------------------===//
let Defs = [D, CC], isCodeGenOnly = 1 in {
def ADDvm16  : Pseudo<(outs DPReg16:$rd), (ins DPReg16:$ra, DPReg16:$rb),
                      "ldd\t$ra\n\taddd\t$rb\n\tstd\t$rd", []>;
def ADDvm16i : Pseudo<(outs DPReg16:$rd), (ins DPReg16:$ra, i16imm:$imm),
                      "ldd\t$ra\n\taddd\t$imm\n\tstd\t$rd", []>;
def SUBvm16  : Pseudo<(outs DPReg16:$rd), (ins DPReg16:$ra, DPReg16:$rb),
                      "ldd\t$ra\n\tsubd\t$rb\n\tstd\t$rd", []>;
def SUBvm16i : Pseudo<(outs DPReg16:$rd), (ins DPReg16:$ra, i16imm:$imm),
                      "ldd\t$ra\n\tsubd\t$imm\n\tstd\t$rd", []>;
}
def : Pat<(add GR16:$a, GR16:$b),  (ADDvm16  GR16:$a, GR16:$b)>;
def : Pat<(add GR16:$a, imm:$b),   (ADDvm16i GR16:$a, imm:$b)>;
def : Pat<(sub GR16:$a, GR16:$b),  (SUBvm16  GR16:$a, GR16:$b)>;
def : Pat<(sub GR16:$a, imm:$b),   (SUBvm16i GR16:$a, imm:$b)>;

//===---------------------------------------------------------------------===//
// Pointer dereference via the always-paging MMRW deref helpers.
//
// A pointer is a 32-bit flat physical address held in a DP-resident GR32. The
// deref is realised by a runtime helper (hand-written 6809 asm in crt) that
// reads the pointer through X, computes the physical page (= addr[25:12]),
// remaps a dedicated far window with the MMRW ($14) side-channel and accesses
// the value through that window. The backend just hands the pointer's DP
// address to the helper (`ldx #dpaddr`) and moves the value to/from D/B.
// The helpers preserve the DP register file ($00-$3F) and the callee-saved
// real registers (Y, U); they clobber only the caller-saved scratch (D, X, CC)
// and the far-window page.
//===---------------------------------------------------------------------===//
let Defs = [D, X, CC, WIN], isCodeGenOnly = 1 in {
def PTRLD16 : Pseudo<(outs DPReg16:$dst), (ins PtrImm:$addr),
                     "ldx\t$addr\n\tjsr\t__ld16\n\tstd\t$dst", []>;
def PTRLD8  : Pseudo<(outs DPReg8:$dst), (ins PtrImm:$addr),
                     "ldx\t$addr\n\tjsr\t__ld8\n\tstb\t$dst", []>;
// Extending i8 loads through a far pointer: __ld8 returns the byte in B, so we
// build the high half explicitly (clra = zero-extend, sex = sign-extend, both
// real 6809 ops) and store the full 16-bit word -- PTRLD8 alone writes only the
// low byte and would leave the high byte undefined.
def PTRLD8ZX : Pseudo<(outs DPReg16:$dst), (ins PtrImm:$addr),
                      "ldx\t$addr\n\tjsr\t__ld8\n\tclra\n\tstd\t$dst", []>;
def PTRLD8SX : Pseudo<(outs DPReg16:$dst), (ins PtrImm:$addr),
                      "ldx\t$addr\n\tjsr\t__ld8\n\tsex\n\tstd\t$dst", []>;
def PTRST16 : Pseudo<(outs), (ins PtrImm:$addr, DPReg16:$val),
                     "ldx\t$addr\n\tldd\t$val\n\tjsr\t__st16", []>;
def PTRST8  : Pseudo<(outs), (ins PtrImm:$addr, DPReg8:$val),
                     "ldx\t$addr\n\tldb\t$val\n\tjsr\t__st8", []>;
// Full i32 load/store through a runtime GR32 pointer (e.g. `*(c?&a:&b)`):
// the helper pages the target block once and moves both 16-bit words. __ld32
// returns the high word in X and the low word in D (big-endian: window+0 = MSB).
// __st32 takes the value on the hw stack -- high word pushed first, then low
// word -- and pops nothing (the caller balances with `leas 4,s`).
def PTRLD32 : Pseudo<(outs DPReg32:$dst), (ins PtrImm:$addr),
                     "ldx\t$addr\n\tjsr\t__ld32\n\tstd\t$dst+2\n\tstx\t$dst", []>;
def PTRST32 : Pseudo<(outs), (ins PtrImm:$addr, DPReg32:$val),
                     "ldd\t$val\n\tpshs\td\n\tldd\t$val+2\n\tpshs\td\n\t"
                     "ldx\t$addr\n\tjsr\t__st32\n\tleas\t4,s", []>;
// Full i64 load/store through a runtime GR32 pointer. __mmr_win pages the
// target block once and returns X = the window effective address; the eight
// big-endian bytes are then moved word-by-word between the window and the
// destination/source DP slot. (Assumes the 8 bytes lie in one 4 KB page, as
// the 16/32-bit deref helpers assume for their bytes.)
def PTRLD64 : Pseudo<(outs DPReg64:$dst), (ins PtrImm:$addr),
                     "ldx\t$addr\n\tjsr\t__mmr_win\n\t"
                     "ldd\t,x\n\tstd\t$dst\n\tldd\t2,x\n\tstd\t$dst+2\n\t"
                     "ldd\t4,x\n\tstd\t$dst+4\n\tldd\t6,x\n\tstd\t$dst+6", []>;
def PTRST64 : Pseudo<(outs), (ins PtrImm:$addr, DPReg64:$val),
                     "ldx\t$addr\n\tjsr\t__mmr_win\n\t"
                     "ldd\t$val\n\tstd\t,x\n\tldd\t$val+2\n\tstd\t2,x\n\t"
                     "ldd\t$val+4\n\tstd\t4,x\n\tldd\t$val+6\n\tstd\t6,x", []>;
}
// doremi-kintex (simd16 + mmrport): the same derefs done in place through the MMR address port, no helper
// call. MADDR $FF80-$FF83 = the pointer (the b3 write commits), PSEL $FF87 = $1D (written once
// at start-up, rt_sbase.inc; whoever changes it puts it back): map page 13 = the block and
// page 14 = the next one, so a 16-bit access across a 4 KB boundary is still right), MLOG $FF84 = the window
// address of that byte -> [$FF84] extended indirect. Same window and the same PSEL as rt_derefk.s.
// sw/bench (2026-11-25): the helper path was ~60 cycles per access on top of the address arithmetic.
def HasInlineDeref : Predicate<"MF->getSubtarget<FR6809Subtarget>().hasMMRPort()">;
let Defs = [D, X, CC, WIN], isCodeGenOnly = 1 in {
def PTRLD16K  : Pseudo<(outs DPReg16:$dst), (ins DPReg32:$addr),
                       "ldd\t$addr\n\tstd\t$$FF80\n\tldd\t$addr+2\n\tstd\t$$FF82\n\t"
                       "ldd\t[$$FF84]\n\tstd\t$dst", []>;
def PTRLD8K   : Pseudo<(outs DPReg8:$dst), (ins DPReg32:$addr),
                       "ldd\t$addr\n\tstd\t$$FF80\n\tldd\t$addr+2\n\tstd\t$$FF82\n\t"
                       "ldb\t[$$FF84]\n\tstb\t$dst", []>;
def PTRLD8ZXK : Pseudo<(outs DPReg16:$dst), (ins DPReg32:$addr),
                       "ldd\t$addr\n\tstd\t$$FF80\n\tldd\t$addr+2\n\tstd\t$$FF82\n\t"
                       "ldb\t[$$FF84]\n\tclra\n\tstd\t$dst", []>;
def PTRLD8SXK : Pseudo<(outs DPReg16:$dst), (ins DPReg32:$addr),
                       "ldd\t$addr\n\tstd\t$$FF80\n\tldd\t$addr+2\n\tstd\t$$FF82\n\t"
                       "ldb\t[$$FF84]\n\tsex\n\tstd\t$dst", []>;
def PTRST16K  : Pseudo<(outs), (ins DPReg32:$addr, DPReg16:$val),
                       "ldd\t$addr\n\tstd\t$$FF80\n\tldd\t$addr+2\n\tstd\t$$FF82\n\t"
                       "ldd\t$val\n\tstd\t[$$FF84]", []>;
def PTRST8K   : Pseudo<(outs), (ins DPReg32:$addr, DPReg8:$val),
                       "ldd\t$addr\n\tstd\t$$FF80\n\tldd\t$addr+2\n\tstd\t$$FF82\n\t"
                       "ldb\t$val\n\tstb\t[$$FF84]", []>;
}
let Predicates = [HasInlineDeref], AddedComplexity = 10 in {
def : Pat<(i16 (load GR32:$addr)),       (PTRLD16K GR32:$addr)>;
def : Pat<(i8  (load GR32:$addr)),       (PTRLD8K  GR32:$addr)>;
def : Pat<(i16 (zextloadi8 GR32:$addr)), (PTRLD8ZXK GR32:$addr)>;
def : Pat<(i16 ( extloadi8 GR32:$addr)), (PTRLD8ZXK GR32:$addr)>;
def : Pat<(i16 (sextloadi8 GR32:$addr)), (PTRLD8SXK GR32:$addr)>;
def : Pat<(store GR16:$val, GR32:$addr), (PTRST16K GR32:$addr, GR16:$val)>;
def : Pat<(store GR8:$val,  GR32:$addr), (PTRST8K  GR32:$addr, GR8:$val)>;
}
def : Pat<(i16 (load GR32:$addr)),       (PTRLD16 GR32:$addr)>;
def : Pat<(i8  (load GR32:$addr)),       (PTRLD8  GR32:$addr)>;
def : Pat<(i16 (zextloadi8 GR32:$addr)), (PTRLD8ZX GR32:$addr)>;
def : Pat<(i16 ( extloadi8 GR32:$addr)), (PTRLD8ZX GR32:$addr)>;
def : Pat<(i16 (sextloadi8 GR32:$addr)), (PTRLD8SX GR32:$addr)>;
def : Pat<(store GR16:$val, GR32:$addr), (PTRST16 GR32:$addr, GR16:$val)>;
def : Pat<(store GR8:$val,  GR32:$addr), (PTRST8  GR32:$addr, GR8:$val)>;
// half (f16) through a runtime pointer: same 16-bit paging deref as i16, with a
// no-op COPY_TO_REGCLASS bridging the FR16/GR16 views (e.g. a `_Float16` array
// indexed by a variable -> a 32-bit physical pointer).
let Predicates = [HasInlineDeref], AddedComplexity = 10 in {     // doremi-kintex: in place (PTRLD*K)
def : Pat<(f16 (load GR32:$addr)),
          (COPY_TO_REGCLASS (PTRLD16K GR32:$addr), FR16)>;
def : Pat<(store FR16:$val, GR32:$addr),
          (PTRST16K GR32:$addr, (COPY_TO_REGCLASS FR16:$val, GR16))>;
}
def : Pat<(f16 (load GR32:$addr)),
          (COPY_TO_REGCLASS (PTRLD16 GR32:$addr), FR16)>;
def : Pat<(store FR16:$val, GR32:$addr),
          (PTRST16 GR32:$addr, (COPY_TO_REGCLASS FR16:$val, GR16))>;
def : Pat<(i32 (load GR32:$addr)),       (PTRLD32 GR32:$addr)>;
def : Pat<(store GR32:$val, GR32:$addr), (PTRST32 GR32:$addr, GR32:$val)>;

//===---------------------------------------------------------------------===//
// Wide (32-bit) VM templates -- pointer arithmetic for GEP. A 32-bit value is
// four big-endian DP bytes (base+0 = MSB .. base+3 = LSB); the templates reach
// the bytes with `$rN+k` (the assembler evaluates `<base+k` as a DP address).
// Carry flows through CC between the half-word operations (LDD leaves C intact).
//===---------------------------------------------------------------------===//
let Defs = [D, CC], isCodeGenOnly = 1 in {
// 32-bit add: low word (addd), then high word with carry (adcb/adca).
def ADDvm32 : Pseudo<(outs DPReg32:$rd), (ins DPReg32:$ra, DPReg32:$rb),
   "ldd\t$ra+2\n\taddd\t$rb+2\n\tstd\t$rd+2\n\t"
   "ldd\t$ra\n\tadcb\t$rb+1\n\tadca\t$rb\n\tstd\t$rd", []>;

// 32-bit subtract: low word (subd, sets the borrow), then high word with
// borrow (sbcb/sbca).
def SUBvm32 : Pseudo<(outs DPReg32:$rd), (ins DPReg32:$ra, DPReg32:$rb),
   "ldd\t$ra+2\n\tsubd\t$rb+2\n\tstd\t$rd+2\n\t"
   "ldd\t$ra\n\tsbcb\t$rb+1\n\tsbca\t$rb\n\tstd\t$rd", []>;

// 32-bit logical left shift by 1 (GEP scale for i16 elements): copy then a
// four-byte shift starting from the LSB.
def SHL1vm32 : Pseudo<(outs DPReg32:$rd), (ins DPReg32:$ra),
   "ldd\t$ra\n\tstd\t$rd\n\tldd\t$ra+2\n\tstd\t$rd+2\n\t"
   "asl\t$rd+3\n\trol\t$rd+2\n\trol\t$rd+1\n\trol\t$rd", []>;

// 32-bit logical right shift by 1: copy then a four-byte shift from the MSB
// (lsr clears bit31), bit carried down through each ror.
def LSR1vm32 : Pseudo<(outs DPReg32:$rd), (ins DPReg32:$ra),
   "ldd\t$ra\n\tstd\t$rd\n\tldd\t$ra+2\n\tstd\t$rd+2\n\t"
   "lsr\t$rd\n\tror\t$rd+1\n\tror\t$rd+2\n\tror\t$rd+3", []>;

// 32-bit arithmetic right shift by 1: like LSR1vm32 but asr on the MSB keeps
// the sign bit.
def ASR1vm32 : Pseudo<(outs DPReg32:$rd), (ins DPReg32:$ra),
   "ldd\t$ra\n\tstd\t$rd\n\tldd\t$ra+2\n\tstd\t$rd+2\n\t"
   "asr\t$rd\n\tror\t$rd+1\n\tror\t$rd+2\n\tror\t$rd+3", []>;

// Sign-extend i16 -> i32: low word = value, high word = 0xFFFF/0x0000 by sign.
def SEXTvm32 : Pseudo<(outs DPReg32:$rd), (ins DPReg16:$ra),
   "ldd\t$ra\n\tstd\t$rd+2\n\tlda\t$ra\n\trola\n\t"
   "ldd\t#0\n\tsbcb\t#0\n\tsbca\t#0\n\tstd\t$rd", []>;

// Zero-extend i16 -> i32: low word = value, high word = 0.
def ZEXTvm32 : Pseudo<(outs DPReg32:$rd), (ins DPReg16:$ra),
   "ldd\t$ra\n\tstd\t$rd+2\n\tldd\t#0\n\tstd\t$rd", []>;

// &local as a 32-bit physical pointer (FrameIndex materialisation -- see
// FR6809ISelDAGToDAG.cpp's FrameIndex case). The hardware stack (S) is NOT
// identity-mapped (physical != logical): on doremi_v2 logical page0 is BRAM at
// physical block $2016 ($02016000), on doremi-kintex it is the per-CPU BRAM at
// physical block $FFF2 ($0FFF2000). A bare zero-extend of the 16-bit S+offset
// address (what ZEXTvm32 does) silently produces a physical pointer into low
// DRAM instead of the stack.
//
// 2026-11-20: the stack's physical offset is no longer a baked-in constant
// (it was $02016000, doremi_v2 only). crt0/farcrt0 compute it ONCE at startup
// from the live MMR mapping of S's logical page and store it in the direct
// page as SBASE ($44-$47, big-endian 32-bit):
//     SBASE = (MMR[S>>12] << 12) - ((S>>12) << 12)
// so &local = SBASE + zext(S+offset). The same image therefore runs on any
// machine / any page0 mapping, as long as the stack stays inside one logical
// page whose mapping does not change while the program runs (true for crt0's
// stack). doremi_v2 gets $02016000 exactly as before.
// DP addresses are written in decimal like the rest of the printed operands:
// <68 = $44 (SBASE high word), <70 = $46 (SBASE low word). LDD leaves C alone,
// so the carry of the low-word add reaches the high word via adcb/adca.
def FRAMEPTRto32 : Pseudo<(outs DPReg32:$rd), (ins DPReg16:$ra),
   "ldd\t$ra\n\taddd\t<70\n\tstd\t$rd+2\n\tldd\t<68\n\tadcb\t#0\n\tadca\t#0\n\tstd\t$rd", []>;

// 32-bit bitwise OR, byte by byte (6809 ora/orb are 8-bit, no carry needed).
// The optimiser turns `base + idx` into `base | idx` when the operands are
// disjoint (e.g. a GVRAM base ORed with a small scaled pixel index), so a real
// i32 OR is needed once a C front end drives codegen.
def ORvm32 : Pseudo<(outs DPReg32:$rd), (ins DPReg32:$ra, DPReg32:$rb),
   "ldd\t$ra\n\tora\t$rb\n\torb\t$rb+1\n\tstd\t$rd\n\tldd\t$ra+2\n\tora\t$rb+2\n\torb\t$rb+3\n\tstd\t$rd+2", []>;

// 32-bit bitwise AND / XOR, byte by byte (same shape as ORvm32). A wide
// `and`/`xor` with a constant composes via SETi32 + these, like add does.
def ANDvm32 : Pseudo<(outs DPReg32:$rd), (ins DPReg32:$ra, DPReg32:$rb),
   "ldd\t$ra\n\tanda\t$rb\n\tandb\t$rb+1\n\tstd\t$rd\n\tldd\t$ra+2\n\tanda\t$rb+2\n\tandb\t$rb+3\n\tstd\t$rd+2", []>;
def XORvm32 : Pseudo<(outs DPReg32:$rd), (ins DPReg32:$ra, DPReg32:$rb),
   "ldd\t$ra\n\teora\t$rb\n\teorb\t$rb+1\n\tstd\t$rd\n\tldd\t$ra+2\n\teora\t$rb+2\n\teorb\t$rb+3\n\tstd\t$rd+2", []>;

// Sign-extend the low 16 bits of an i32 in place (ISD::SIGN_EXTEND_INREG from
// i16, as -O0 emits when a 16-bit `int` index is widened to pointer width):
// keep the low word, recompute the high word from its sign bit.
def SEXTINR16vm32 : Pseudo<(outs DPReg32:$rd), (ins DPReg32:$ra),
   "ldd\t$ra+2\n\tstd\t$rd+2\n\tlda\t$ra+2\n\trola\n\t"
   "ldd\t#0\n\tsbcb\t#0\n\tsbca\t#0\n\tstd\t$rd", []>;
// Sign-extend the low 8 bits of an i32 in place (SIGN_EXTEND_INREG from i8):
// take the LSB ($ra+3), SEX it to 16 bits, and replicate the sign byte up.
def SEXTINR8vm32 : Pseudo<(outs DPReg32:$rd), (ins DPReg32:$ra),
   "ldb\t$ra+3\n\tsex\n\tstd\t$rd+2\n\tsta\t$rd\n\tsta\t$rd+1", []>;
}
// Materialize a 32-bit constant into the two big-endian DP words. Split in
// expandPostRAPseudo (FR6809InstrInfo.cpp) into two 16-bit immediate loads with
// the words sliced in C++: the assembler's `/` is signed, so slicing in the
// AsmString (#v/65536) gave the wrong high word for high-bit-set constants.
let Defs = [D, CC], isCodeGenOnly = 1, isPseudo = 1 in
def SETi32 : Pseudo<(outs DPReg32:$rd), (ins i32imm:$imm), "", []>;
def : Pat<(i32 imm:$v), (SETi32 imm:$v)>;

// Materialize the address of a module *data/code symbol* (global/extern) into a
// 32-bit physical pointer as an absolute constant the driver computes:
// __phys_<sym>. For resident data that is its identity-mapped link address; for
// a far symbol it is block<<12 + (linkaddr - $9000). The driver supplies
// `__phys_<sym> equ <const>` to the blob assembly (lwasm's `/` and `&` slice it
// at assemble time -- an external reloc could not be divided). No MODBASE add:
// the physical address is baked per-symbol at link time, uniformly for resident
// and far code (residency is a link-time fact, invisible to the compiler).
// The symbol operand prints `#(__phys_<sym>)` -- the `#(` ... `)` comes from
// printPhysImm and the `__phys_` prefix from MCInstLower (only for this opcode),
// so the AsmString slices the parenthesised expression: `#(__phys_<sym>)/65536`
// (hi) and `#(__phys_<sym>)&65535` (lo). The parentheses matter once a folded
// symbol offset is present (`__phys_<sym>+off`), or `/` would bind before `+`.
// lwasm evaluates `/` and `&` at assemble time.
let Defs = [D, CC], isCodeGenOnly = 1 in
def SETptrPhys : Pseudo<(outs DPReg32:$rd), (ins PhysImm:$sym),
   "ldd\t$sym/65536\n\tstd\t$rd\n\tldd\t$sym&65535\n\tstd\t$rd+2", []>;
// array base + index: the base goes into the add as immediates (2026-12-19)
let Defs = [D, CC], isCodeGenOnly = 1 in
def ADDptrPhys : Pseudo<(outs DPReg32:$rd), (ins DPReg32:$ra, PhysImm:$sym),
   "ldd\t$ra+2\n\taddd\t$sym&65535\n\tstd\t$rd+2\n\tldd\t$ra\n\t"
   "adcb\t$sym/65536&255\n\tadca\t$sym/16777216\n\tstd\t$rd", []>;
def : Pat<(add GR32:$a, (i32 (FR6809Wrapper tglobaladdr:$dst))),  (ADDptrPhys GR32:$a, tglobaladdr:$dst)>;
def : Pat<(add GR32:$a, (i32 (FR6809Wrapper texternalsym:$dst))), (ADDptrPhys GR32:$a, texternalsym:$dst)>;
def : Pat<(i32 (FR6809Wrapper tglobaladdr:$dst)),  (SETptrPhys tglobaladdr:$dst)>;
def : Pat<(i32 (FR6809Wrapper texternalsym:$dst)), (SETptrPhys texternalsym:$dst)>;

// A block address (address-of-label / computed goto) names a basic block in the
// *same* function, which executes in the 16-bit logical PC window where it is
// linked (resident link address, or the $9xxx code window for a far blob). So
// the pointer is that window-logical link address with a zero high word -- not a
// physical address, no __phys, no MODBASE. The low word is a plain 16-bit reloc
// the blob link resolves locally.
let Defs = [D, CC], isCodeGenOnly = 1 in
def SETptrWin : Pseudo<(outs DPReg32:$rd), (ins i32imm:$sym),
   "ldd\t#0\n\tstd\t$rd\n\tldd\t$sym\n\tstd\t$rd+2", []>;
def : Pat<(i32 (FR6809Wrapper tblockaddress:$dst)), (SETptrWin tblockaddress:$dst)>;

//===---------------------------------------------------------------------===//
// Resident i32 load/store (struct / long locals, i32 spills, i32 globals).
// A 32-bit value in a resident location -- a stack slot (`disp,s`) or an
// identity-mapped global (`addr`) -- is moved as two 16-bit halves; no MMR
// paging is needed because the address is already inside the CPU's 16-bit
// window. The displacement+2 byte offset that the second half needs can't be
// spelled with the `<base+k` direct-page trick the wide DP templates use (the
// memory operand prints `disp,s`, so `$src+2` would land after the comma), so
// these are kept as pseudos and split after frame-index elimination
// (expandPostRAPseudo) into two MOV16, the low word at displacement+2
// (big-endian: base+0 = MSB = high word).
//===---------------------------------------------------------------------===//
let isPseudo = 1, isCodeGenOnly = 1, Defs = [D, CC] in {
let mayLoad = 1, canFoldAsLoad = 1 in
def MOV32rm : Pseudo<(outs GR32:$rd), (ins memsrc:$src), "", []>;
let mayStore = 1 in
def MOV32mr : Pseudo<(outs), (ins memdst:$dst, GR32:$rs), "", []>;
}
def : Pat<(i32 (load addr:$src)),      (MOV32rm addr:$src)>;
def : Pat<(store GR32:$rs, addr:$dst), (MOV32mr addr:$dst, GR32:$rs)>;

// Narrow loads through a far pointer widened straight to i32 (e.g. an
// `unsigned char` table entry zero-extended to an i32 array index, as computed
// goto / threaded code produces): load the narrow value via the byte/word
// helper, then widen with the i32 VM template. SEXTLOAD i8/i16 are Expand, so
// only the zero/any-extending forms reach here.
let Predicates = [HasInlineDeref], AddedComplexity = 10 in {     // doremi-kintex: in place (PTRLD*K)
def : Pat<(i32 (zextloadi8  GR32:$a)), (ZEXTvm32 (PTRLD8ZXK GR32:$a))>;
def : Pat<(i32 ( extloadi8  GR32:$a)), (ZEXTvm32 (PTRLD8ZXK GR32:$a))>;
def : Pat<(i32 (zextloadi16 GR32:$a)), (ZEXTvm32 (PTRLD16K  GR32:$a))>;
def : Pat<(i32 ( extloadi16 GR32:$a)), (ZEXTvm32 (PTRLD16K  GR32:$a))>;
def : Pat<(i32 (sextloadi16 GR32:$a)), (SEXTvm32 (PTRLD16K  GR32:$a))>;
}
def : Pat<(i32 (zextloadi8  GR32:$a)), (ZEXTvm32 (PTRLD8ZX GR32:$a))>;
def : Pat<(i32 ( extloadi8  GR32:$a)), (ZEXTvm32 (PTRLD8ZX GR32:$a))>;
def : Pat<(i32 (zextloadi16 GR32:$a)), (ZEXTvm32 (PTRLD16  GR32:$a))>;
def : Pat<(i32 ( extloadi16 GR32:$a)), (ZEXTvm32 (PTRLD16  GR32:$a))>;
def : Pat<(i32 (sextloadi16 GR32:$a)), (SEXTvm32 (PTRLD16  GR32:$a))>;
def : Pat<(i32 (sextloadi16 addr:$a)), (SEXTvm32 (MOV16rm addr:$a))>;

def : Pat<(add GR32:$a, GR32:$b), (ADDvm32 GR32:$a, GR32:$b)>;
def : Pat<(sub GR32:$a, GR32:$b), (SUBvm32 GR32:$a, GR32:$b)>;
def : Pat<(or  GR32:$a, GR32:$b), (ORvm32  GR32:$a, GR32:$b)>;
def : Pat<(and GR32:$a, GR32:$b), (ANDvm32 GR32:$a, GR32:$b)>;
def : Pat<(xor GR32:$a, GR32:$b), (XORvm32 GR32:$a, GR32:$b)>;
def : Pat<(sext_inreg GR32:$a, i16), (SEXTINR16vm32 GR32:$a)>;
def : Pat<(sext_inreg GR32:$a, i8),  (SEXTINR8vm32  GR32:$a)>;

//===---------------------------------------------------------------------===//
// Wide (64-bit) VM templates -- `long`/i64 arithmetic. An i64 is eight
// big-endian DP bytes ($qN+0 = MSB .. $qN+7 = LSB). The carry/borrow flows
// through CC between the four 16-bit word operations (LDD leaves C intact),
// exactly like the 32-bit templates but two words longer.
//===---------------------------------------------------------------------===//
let Defs = [D, CC], isCodeGenOnly = 1 in {
// 64-bit add: LSB word first (addd), then each higher word with carry.
def ADDvm64 : Pseudo<(outs DPReg64:$rd), (ins DPReg64:$ra, DPReg64:$rb),
   "ldd\t$ra+6\n\taddd\t$rb+6\n\tstd\t$rd+6\n\t"
   "ldd\t$ra+4\n\tadcb\t$rb+5\n\tadca\t$rb+4\n\tstd\t$rd+4\n\t"
   "ldd\t$ra+2\n\tadcb\t$rb+3\n\tadca\t$rb+2\n\tstd\t$rd+2\n\t"
   "ldd\t$ra\n\tadcb\t$rb+1\n\tadca\t$rb\n\tstd\t$rd", []>;

// 64-bit subtract: LSB word first (subd, sets borrow), then sbc up the words.
def SUBvm64 : Pseudo<(outs DPReg64:$rd), (ins DPReg64:$ra, DPReg64:$rb),
   "ldd\t$ra+6\n\tsubd\t$rb+6\n\tstd\t$rd+6\n\t"
   "ldd\t$ra+4\n\tsbcb\t$rb+5\n\tsbca\t$rb+4\n\tstd\t$rd+4\n\t"
   "ldd\t$ra+2\n\tsbcb\t$rb+3\n\tsbca\t$rb+2\n\tstd\t$rd+2\n\t"
   "ldd\t$ra\n\tsbcb\t$rb+1\n\tsbca\t$rb\n\tstd\t$rd", []>;

// 64-bit bitwise OR/AND/XOR, byte by byte (8-bit ops, no carry).
def ORvm64 : Pseudo<(outs DPReg64:$rd), (ins DPReg64:$ra, DPReg64:$rb),
   "ldd\t$ra\n\tora\t$rb\n\torb\t$rb+1\n\tstd\t$rd\n\tldd\t$ra+2\n\tora\t$rb+2\n\torb\t$rb+3\n\tstd\t$rd+2\n\tldd\t$ra+4\n\tora\t$rb+4\n\torb\t$rb+5\n\tstd\t$rd+4\n\tldd\t$ra+6\n\tora\t$rb+6\n\torb\t$rb+7\n\tstd\t$rd+6", []>;
def ANDvm64 : Pseudo<(outs DPReg64:$rd), (ins DPReg64:$ra, DPReg64:$rb),
   "ldd\t$ra\n\tanda\t$rb\n\tandb\t$rb+1\n\tstd\t$rd\n\tldd\t$ra+2\n\tanda\t$rb+2\n\tandb\t$rb+3\n\tstd\t$rd+2\n\tldd\t$ra+4\n\tanda\t$rb+4\n\tandb\t$rb+5\n\tstd\t$rd+4\n\tldd\t$ra+6\n\tanda\t$rb+6\n\tandb\t$rb+7\n\tstd\t$rd+6", []>;
def XORvm64 : Pseudo<(outs DPReg64:$rd), (ins DPReg64:$ra, DPReg64:$rb),
   "ldd\t$ra\n\teora\t$rb\n\teorb\t$rb+1\n\tstd\t$rd\n\tldd\t$ra+2\n\teora\t$rb+2\n\teorb\t$rb+3\n\tstd\t$rd+2\n\tldd\t$ra+4\n\teora\t$rb+4\n\teorb\t$rb+5\n\tstd\t$rd+4\n\tldd\t$ra+6\n\teora\t$rb+6\n\teorb\t$rb+7\n\tstd\t$rd+6", []>;

// Sign-extend i32 -> i64: low dword = value, high dword = 0x00000000/0xFFFFFFFF
// by the sign of the input's MSB.
def SEXTvm64 : Pseudo<(outs DPReg64:$rd), (ins DPReg32:$ra),
   "ldd\t$ra\n\tstd\t$rd+4\n\tldd\t$ra+2\n\tstd\t$rd+6\n\t"
   "lda\t$ra\n\trola\n\tldd\t#0\n\tsbcb\t#0\n\tsbca\t#0\n\tstd\t$rd\n\tstd\t$rd+2", []>;

// Zero-extend i32 -> i64: low dword = value, high dword = 0.
def ZEXTvm64 : Pseudo<(outs DPReg64:$rd), (ins DPReg32:$ra),
   "ldd\t$ra\n\tstd\t$rd+4\n\tldd\t$ra+2\n\tstd\t$rd+6\n\t"
   "ldd\t#0\n\tstd\t$rd\n\tstd\t$rd+2", []>;

// 64-bit single-step shifts by 1 (constant-count chains from LowerShifts and
// the variable-count loop inserter). Copy 8 bytes, then shift: left starts at
// the LSB (+7) with asl/rol up; logical/arith right start at the MSB (+0) with
// lsr/asr then ror down.
def SHL1vm64 : Pseudo<(outs DPReg64:$rd), (ins DPReg64:$ra),
   "ldd\t$ra\n\tstd\t$rd\n\tldd\t$ra+2\n\tstd\t$rd+2\n\tldd\t$ra+4\n\tstd\t$rd+4\n\tldd\t$ra+6\n\tstd\t$rd+6\n\t"
   "asl\t$rd+7\n\trol\t$rd+6\n\trol\t$rd+5\n\trol\t$rd+4\n\trol\t$rd+3\n\trol\t$rd+2\n\trol\t$rd+1\n\trol\t$rd", []>;
def LSR1vm64 : Pseudo<(outs DPReg64:$rd), (ins DPReg64:$ra),
   "ldd\t$ra\n\tstd\t$rd\n\tldd\t$ra+2\n\tstd\t$rd+2\n\tldd\t$ra+4\n\tstd\t$rd+4\n\tldd\t$ra+6\n\tstd\t$rd+6\n\t"
   "lsr\t$rd\n\tror\t$rd+1\n\tror\t$rd+2\n\tror\t$rd+3\n\tror\t$rd+4\n\tror\t$rd+5\n\tror\t$rd+6\n\tror\t$rd+7", []>;
def ASR1vm64 : Pseudo<(outs DPReg64:$rd), (ins DPReg64:$ra),
   "ldd\t$ra\n\tstd\t$rd\n\tldd\t$ra+2\n\tstd\t$rd+2\n\tldd\t$ra+4\n\tstd\t$rd+4\n\tldd\t$ra+6\n\tstd\t$rd+6\n\t"
   "asr\t$rd\n\tror\t$rd+1\n\tror\t$rd+2\n\tror\t$rd+3\n\tror\t$rd+4\n\tror\t$rd+5\n\tror\t$rd+6\n\tror\t$rd+7", []>;
}

// Materialise a 64-bit constant -> four big-endian DP words (split in C++,
// like SETi32, to avoid the assembler's signed `/`).
let Defs = [D, CC], isCodeGenOnly = 1, isPseudo = 1 in
def SETi64 : Pseudo<(outs DPReg64:$rd), (ins i64imm:$imm), "", []>;
def : Pat<(i64 imm:$v), (SETi64 imm:$v)>;

// Resident i64 load/store (long locals/globals/spills): four 16-bit halves,
// split after frame-index elimination (expandPostRAPseudo), low word at +2 etc.
let isPseudo = 1, isCodeGenOnly = 1, Defs = [D, CC] in {
let mayLoad = 1, canFoldAsLoad = 1 in
def MOV64rm : Pseudo<(outs GR64:$rd), (ins memsrc:$src), "", []>;
let mayStore = 1 in
def MOV64mr : Pseudo<(outs), (ins memdst:$dst, GR64:$rs), "", []>;
}

def : Pat<(add GR64:$a, GR64:$b), (ADDvm64 GR64:$a, GR64:$b)>;
def : Pat<(sub GR64:$a, GR64:$b), (SUBvm64 GR64:$a, GR64:$b)>;
def : Pat<(or  GR64:$a, GR64:$b), (ORvm64  GR64:$a, GR64:$b)>;
def : Pat<(and GR64:$a, GR64:$b), (ANDvm64 GR64:$a, GR64:$b)>;
def : Pat<(xor GR64:$a, GR64:$b), (XORvm64 GR64:$a, GR64:$b)>;
def : Pat<(i64 (sext   GR32:$a)), (SEXTvm64 GR32:$a)>;
def : Pat<(i64 (zext   GR32:$a)), (ZEXTvm64 GR32:$a)>;
def : Pat<(i64 (anyext GR32:$a)), (ZEXTvm64 GR32:$a)>;
// Constant-count i64 shifts: LowerShifts chains these single-step nodes.
def : Pat<(FR6809rla  GR64:$rs), (SHL1vm64 GR64:$rs)>;
def : Pat<(FR6809rrcl GR64:$rs), (LSR1vm64 GR64:$rs)>;
def : Pat<(FR6809rra  GR64:$rs), (ASR1vm64 GR64:$rs)>;
def : Pat<(i32 (trunc GR64:$a)), (EXTRACT_SUBREG GR64:$a, sub_dword_lo)>;
def : Pat<(i64 (load addr:$src)),      (MOV64rm addr:$src)>;
def : Pat<(store GR64:$rs, addr:$dst), (MOV64mr addr:$dst, GR64:$rs)>;
def : Pat<(i64 (load GR32:$addr)),       (PTRLD64 GR32:$addr)>;
def : Pat<(store GR64:$val, GR32:$addr), (PTRST64 GR32:$addr, GR64:$val)>;

//===---------------------------------------------------------------------===//
// v4f16 on the doremi-kintex fp16 SIMD unit (FeatureSIMD16; the patterns only
// apply when v4f16 is a legal type, i.e. with the feature).
//
// The unit reads/writes the CPU's own BRAM = page 0 = the direct page, so a
// v4f16 in Q<n> is already where the unit wants it. One op = four I/O byte
// writes: $FF88 VD, $FF89 VA, $FF8A VB (each = DP byte address / 2), then
// $FF8B VOP (op number; bit4 = 1 lane). Two `std`s write them in that order
// (the 6809 stores A then B); the VOP write stalls the CPU until the result is
// back in DP. Op numbers: rtl/simd16.v (0 ADD 1 SUB 2 MUL 3 DIV 4 SQRT 8 NEG
// 9 ABS 10 MIN 11 MAX 14 MAC 15 RSQ). Since 2026-11-21 the unit is
// asynchronous: the VOP write stalls only until the operands are read, and
// the hardware holds any access to the result (or the next VOP) until it is
// written, so these templates need no change.
//===---------------------------------------------------------------------===//
def SIMDLoc64 : RegisterOperand<VR64> { let PrintMethod = "printSIMDLoc"; }
def DPRegV64  : RegisterOperand<VR64> { let PrintMethod = "printDPReg"; }

let Defs = [D, CC], isCodeGenOnly = 1 in {
class VOP4<int op> : Pseudo<(outs SIMDLoc64:$rd), (ins SIMDLoc64:$ra, SIMDLoc64:$rb),
   !strconcat("ldd\t#$rd*256+$ra\n\tstd\t$$FF88\n\tldd\t#$rb*256+",
              !cast<string>(op), "\n\tstd\t$$FF8A"), []>;
class VOP4u<int op> : Pseudo<(outs SIMDLoc64:$rd), (ins SIMDLoc64:$ra),
   !strconcat("ldd\t#$rd*256+$ra\n\tstd\t$$FF88\n\tldd\t#$ra*256+",
              !cast<string>(op), "\n\tstd\t$$FF8A"), []>;
def VADDv4  : VOP4<0>;
def VSUBv4  : VOP4<1>;
def VMULv4  : VOP4<2>;
def VDIVv4  : VOP4<3>;
def VSQRTv4 : VOP4u<4>;
def VNEGv4  : VOP4u<8>;
def VABSv4  : VOP4u<9>;
def VMINv4  : VOP4<10>;
def VMAXv4  : VOP4<11>;
def VRSQv4  : VOP4u<15>;
// MAC: rd = ra * rb + rd (the unit reads rd as the addend; rd tied to $rc).
let Constraints = "$rd = $rc" in
def VMACv4  : Pseudo<(outs SIMDLoc64:$rd), (ins SIMDLoc64:$ra, SIMDLoc64:$rb, SIMDLoc64:$rc),
   "ldd\t#$rd*256+$ra\n\tstd\t$$FF88\n\tldd\t#$rb*256+14\n\tstd\t$$FF8A", []>;
}
// MAC (op 14) rounds the product and then the sum, exactly like a separate
// fmul + fadd, so (fadd (fmul a, b), c) may always use it (no fast-math). Only
// when the product has no other use (else the multiply would be done twice).
def fmul_oneuse : PatFrag<(ops node:$a, node:$b), (fmul node:$a, node:$b), [{
  return N->hasOneUse();
}]>;
def : Pat<(fadd (fmul_oneuse VR64:$a, VR64:$b), VR64:$c), (VMACv4 VR64:$a, VR64:$b, VR64:$c)>;
def : Pat<(fadd VR64:$c, (fmul_oneuse VR64:$a, VR64:$b)), (VMACv4 VR64:$a, VR64:$b, VR64:$c)>;
// RSQ (op 15) = 1 / sqrt(a), SQRT then DIV (each rounded once, same as the two
// ops). Formed by a DAG combine from (fdiv splat(1.0), (fsqrt a)).
def FR6809vrsq : SDNode<"FR6809ISD::VRSQ", SDTFPUnaryOp>;
def : Pat<(FR6809vrsq VR64:$a), (VRSQv4 VR64:$a)>;
def : Pat<(fadd    VR64:$a, VR64:$b), (VADDv4 VR64:$a, VR64:$b)>;
def : Pat<(fsub    VR64:$a, VR64:$b), (VSUBv4 VR64:$a, VR64:$b)>;
def : Pat<(fmul    VR64:$a, VR64:$b), (VMULv4 VR64:$a, VR64:$b)>;
def : Pat<(fdiv    VR64:$a, VR64:$b), (VDIVv4 VR64:$a, VR64:$b)>;
def : Pat<(fminnum VR64:$a, VR64:$b), (VMINv4 VR64:$a, VR64:$b)>;
def : Pat<(fmaxnum VR64:$a, VR64:$b), (VMAXv4 VR64:$a, VR64:$b)>;
def : Pat<(fsqrt   VR64:$a), (VSQRTv4 VR64:$a)>;
def : Pat<(fneg    VR64:$a), (VNEGv4  VR64:$a)>;
def : Pat<(fabs    VR64:$a), (VABSv4  VR64:$a)>;

// Memory and bitcasts: the i64 carrier moves (VR64 == GR64 storage).
def : Pat<(v4f16 (load addr:$src)), (COPY_TO_REGCLASS (MOV64rm addr:$src), VR64)>;
def : Pat<(store VR64:$v, addr:$dst), (MOV64mr addr:$dst, (COPY_TO_REGCLASS VR64:$v, GR64))>;
// v4f16 through a pointer: the same 8-byte moves as PTRLD64 / PTRST64, but with VR64 operands so the
// vector can land in V8..V29 (2026-12-18, see the build_vector note below)
let Defs = [D, X, CC, WIN], isCodeGenOnly = 1 in {
def PTRLDv4 : Pseudo<(outs DPRegV64:$dst), (ins PtrImm:$addr),
                     "ldx\t$addr\n\tjsr\t__mmr_win\n\t"
                     "ldd\t,x\n\tstd\t$dst\n\tldd\t2,x\n\tstd\t$dst+2\n\t"
                     "ldd\t4,x\n\tstd\t$dst+4\n\tldd\t6,x\n\tstd\t$dst+6", []>;
def PTRSTv4 : Pseudo<(outs), (ins PtrImm:$addr, DPRegV64:$val),
                     "ldx\t$addr\n\tjsr\t__mmr_win\n\t"
                     "ldd\t$val\n\tstd\t,x\n\tldd\t$val+2\n\tstd\t2,x\n\t"
                     "ldd\t$val+4\n\tstd\t4,x\n\tldd\t$val+6\n\tstd\t6,x", []>;
}
def : Pat<(v4f16 (load GR32:$addr)), (PTRLDv4 GR32:$addr)>;
def : Pat<(store VR64:$v, GR32:$addr), (PTRSTv4 GR32:$addr, VR64:$v)>;
def : Pat<(v4f16 (bitconvert GR64:$x)), (COPY_TO_REGCLASS GR64:$x, VR64)>;
def : Pat<(i64 (bitconvert VR64:$x)), (COPY_TO_REGCLASS VR64:$x, GR64)>;

// Lanes (lane i = DP bytes 2i..2i+1 of the carrier) are moved with plain DP
// word copies, not sub-registers: composed lane sub-register indices on the
// Q carriers came out as unrelated leaf lanes in TableGen's tables (and would
// change the i64/i128 tables), so lanes go through these small templates.
// build_vector writes $rd while still reading the lane sources, so $rd is
// early-clobber; insert rewrites one lane of $v in place ($rd tied to $v).
def DPRegF16 : RegisterOperand<FR16> { let PrintMethod = "printDPReg"; }

// Lane-wise select on a v4f16 compare: VSELCC(a, b, x, y, mask) = lane i is
// x[i] if the fp16 compare class of (a[i], b[i]) is in mask, else y[i]. mask
// is the one-hot class set of rtl/simd16.v's CMP {bit0 LT, bit1 EQ, bit2 GT,
// bit3 UN}. Formed by a DAG combine from (vselect (setcc a, b, cc), x, y)
// before type legalisation, so the v4i1 / v4i16 mask never needs a type.
// One SIMD CMP writes the per-lane one-hot into $rd; then each lane tests its
// low byte and copies x or y over it. $rd is early-clobber (it is written
// before x / y are read). $rd prints as a bare DP address (for both `<$rd+k`
// and the SIMD location `$rd/2`; small positive values, so `/` is safe).
def SDT_FR6809VSelCC : SDTypeProfile<1, 5, [SDTCisVT<0, v4f16>, SDTCisVT<1, v4f16>,
    SDTCisVT<2, v4f16>, SDTCisVT<3, v4f16>, SDTCisVT<4, v4f16>, SDTCisVT<5, i8>]>;
def FR6809vselcc : SDNode<"FR6809ISD::VSELCC", SDT_FR6809VSelCC>;
def DPAddr64  : RegisterOperand<VR64> { let PrintMethod = "printDPAddr"; }
class VSelLane<int L> {
  string s = !strconcat(
    "\n\tlda\t<$rd+", !cast<string>(!add(!mul(L, 2), 1)),
    "\n\tbita\t$m\n\tbeq\t*+6",
    "\n\tldd\t$x+", !cast<string>(!mul(L, 2)),
    "\n\tbra\t*+4",
    "\n\tldd\t$y+", !cast<string>(!mul(L, 2)),
    "\n\tstd\t<$rd+", !cast<string>(!mul(L, 2)));
}
let Defs = [D, CC], isCodeGenOnly = 1, Constraints = "@earlyclobber $rd" in
def VSELCCv4 : Pseudo<(outs DPAddr64:$rd),
                      (ins SIMDLoc64:$a, SIMDLoc64:$b, DPRegV64:$x, DPRegV64:$y, i8imm:$m),
   !strconcat("ldd\t#$rd/2*256+$a\n\tstd\t$$FF88\n\tldd\t#$b*256+7\n\tstd\t$$FF8A",
              VSelLane<0>.s, VSelLane<1>.s, VSelLane<2>.s, VSelLane<3>.s), []>;
def : Pat<(FR6809vselcc VR64:$a, VR64:$b, VR64:$x, VR64:$y, (i8 timm:$m)),
          (VSELCCv4 VR64:$a, VR64:$b, VR64:$x, VR64:$y, timm:$m)>;
let Defs = [D, CC], isCodeGenOnly = 1 in {
let Constraints = "@earlyclobber $rd" in
def VBUILDv4 : Pseudo<(outs DPRegV64:$rd), (ins DPRegF16:$a, DPRegF16:$b, DPRegF16:$c, DPRegF16:$d),
   "ldd\t$a\n\tstd\t$rd\n\tldd\t$b\n\tstd\t$rd+2\n\t"
   "ldd\t$c\n\tstd\t$rd+4\n\tldd\t$d\n\tstd\t$rd+6", []>;
foreach L = 0-3 in {
def VEXT#L#v4 : Pseudo<(outs DPRegF16:$rd), (ins DPRegV64:$v),
   !strconcat("ldd\t$v+", !cast<string>(!mul(L, 2)), "\n\tstd\t$rd"), []>;
let Constraints = "$rd = $v" in
def VINS#L#v4 : Pseudo<(outs DPRegV64:$rd), (ins DPRegV64:$v, DPRegF16:$x),
   !strconcat("ldd\t$x\n\tstd\t$rd+", !cast<string>(!mul(L, 2))), []>;
}
}
// 2026-12-18: these take / give VR64 directly (they used to go through GR64 = Q0..Q7 only). Pinning a
// built vector to Q (which overlaps R0..R31) made a loop's loop-invariant coefficient vectors spill once
// the scalar code in the loop needed the R registers, even with V8..V29 free (sw/donut).
def : Pat<(v4f16 (build_vector FR16:$a, FR16:$b, FR16:$c, FR16:$d)),
          (VBUILDv4 FR16:$a, FR16:$b, FR16:$c, FR16:$d)>;
foreach L = 0-3 in {
def : Pat<(f16 (extractelt VR64:$v, L)),
          (!cast<Instruction>("VEXT"#L#"v4") VR64:$v)>;
def : Pat<(insertelt VR64:$v, FR16:$x, L),
          (!cast<Instruction>("VINS"#L#"v4") VR64:$v, FR16:$x)>;
}

//===---------------------------------------------------------------------===//
// Wide (128-bit) VM templates -- i128. Sixteen big-endian DP bytes
// ($oN+0 = MSB .. $oN+15 = LSB); same shape as the 32/64-bit templates, four
// 16-bit words longer.
//===---------------------------------------------------------------------===//
let Defs = [D, CC], isCodeGenOnly = 1 in {
def ADDvm128 : Pseudo<(outs DPReg128:$rd), (ins DPReg128:$ra, DPReg128:$rb),
   "ldd\t$ra+14\n\taddd\t$rb+14\n\tstd\t$rd+14\n\t"
   "ldd\t$ra+12\n\tadcb\t$rb+13\n\tadca\t$rb+12\n\tstd\t$rd+12\n\t"
   "ldd\t$ra+10\n\tadcb\t$rb+11\n\tadca\t$rb+10\n\tstd\t$rd+10\n\t"
   "ldd\t$ra+8\n\tadcb\t$rb+9\n\tadca\t$rb+8\n\tstd\t$rd+8\n\t"
   "ldd\t$ra+6\n\tadcb\t$rb+7\n\tadca\t$rb+6\n\tstd\t$rd+6\n\t"
   "ldd\t$ra+4\n\tadcb\t$rb+5\n\tadca\t$rb+4\n\tstd\t$rd+4\n\t"
   "ldd\t$ra+2\n\tadcb\t$rb+3\n\tadca\t$rb+2\n\tstd\t$rd+2\n\t"
   "ldd\t$ra\n\tadcb\t$rb+1\n\tadca\t$rb\n\tstd\t$rd", []>;
def SUBvm128 : Pseudo<(outs DPReg128:$rd), (ins DPReg128:$ra, DPReg128:$rb),
   "ldd\t$ra+14\n\tsubd\t$rb+14\n\tstd\t$rd+14\n\t"
   "ldd\t$ra+12\n\tsbcb\t$rb+13\n\tsbca\t$rb+12\n\tstd\t$rd+12\n\t"
   "ldd\t$ra+10\n\tsbcb\t$rb+11\n\tsbca\t$rb+10\n\tstd\t$rd+10\n\t"
   "ldd\t$ra+8\n\tsbcb\t$rb+9\n\tsbca\t$rb+8\n\tstd\t$rd+8\n\t"
   "ldd\t$ra+6\n\tsbcb\t$rb+7\n\tsbca\t$rb+6\n\tstd\t$rd+6\n\t"
   "ldd\t$ra+4\n\tsbcb\t$rb+5\n\tsbca\t$rb+4\n\tstd\t$rd+4\n\t"
   "ldd\t$ra+2\n\tsbcb\t$rb+3\n\tsbca\t$rb+2\n\tstd\t$rd+2\n\t"
   "ldd\t$ra\n\tsbcb\t$rb+1\n\tsbca\t$rb\n\tstd\t$rd", []>;
// bitwise: 16 bytes, byte by byte. The asmstring is built from a foreach in a
// multiclass would be cleaner, but spelled out for parity with vm32/vm64.
def ORvm128 : Pseudo<(outs DPReg128:$rd), (ins DPReg128:$ra, DPReg128:$rb),
   "lda\t$ra\n\tora\t$rb\n\tsta\t$rd\n\tlda\t$ra+1\n\tora\t$rb+1\n\tsta\t$rd+1\n\t"
   "lda\t$ra+2\n\tora\t$rb+2\n\tsta\t$rd+2\n\tlda\t$ra+3\n\tora\t$rb+3\n\tsta\t$rd+3\n\t"
   "lda\t$ra+4\n\tora\t$rb+4\n\tsta\t$rd+4\n\tlda\t$ra+5\n\tora\t$rb+5\n\tsta\t$rd+5\n\t"
   "lda\t$ra+6\n\tora\t$rb+6\n\tsta\t$rd+6\n\tlda\t$ra+7\n\tora\t$rb+7\n\tsta\t$rd+7\n\t"
   "lda\t$ra+8\n\tora\t$rb+8\n\tsta\t$rd+8\n\tlda\t$ra+9\n\tora\t$rb+9\n\tsta\t$rd+9\n\t"
   "lda\t$ra+10\n\tora\t$rb+10\n\tsta\t$rd+10\n\tlda\t$ra+11\n\tora\t$rb+11\n\tsta\t$rd+11\n\t"
   "lda\t$ra+12\n\tora\t$rb+12\n\tsta\t$rd+12\n\tlda\t$ra+13\n\tora\t$rb+13\n\tsta\t$rd+13\n\t"
   "lda\t$ra+14\n\tora\t$rb+14\n\tsta\t$rd+14\n\tlda\t$ra+15\n\tora\t$rb+15\n\tsta\t$rd+15", []>;
def ANDvm128 : Pseudo<(outs DPReg128:$rd), (ins DPReg128:$ra, DPReg128:$rb),
   "lda\t$ra\n\tanda\t$rb\n\tsta\t$rd\n\tlda\t$ra+1\n\tanda\t$rb+1\n\tsta\t$rd+1\n\t"
   "lda\t$ra+2\n\tanda\t$rb+2\n\tsta\t$rd+2\n\tlda\t$ra+3\n\tanda\t$rb+3\n\tsta\t$rd+3\n\t"
   "lda\t$ra+4\n\tanda\t$rb+4\n\tsta\t$rd+4\n\tlda\t$ra+5\n\tanda\t$rb+5\n\tsta\t$rd+5\n\t"
   "lda\t$ra+6\n\tanda\t$rb+6\n\tsta\t$rd+6\n\tlda\t$ra+7\n\tanda\t$rb+7\n\tsta\t$rd+7\n\t"
   "lda\t$ra+8\n\tanda\t$rb+8\n\tsta\t$rd+8\n\tlda\t$ra+9\n\tanda\t$rb+9\n\tsta\t$rd+9\n\t"
   "lda\t$ra+10\n\tanda\t$rb+10\n\tsta\t$rd+10\n\tlda\t$ra+11\n\tanda\t$rb+11\n\tsta\t$rd+11\n\t"
   "lda\t$ra+12\n\tanda\t$rb+12\n\tsta\t$rd+12\n\tlda\t$ra+13\n\tanda\t$rb+13\n\tsta\t$rd+13\n\t"
   "lda\t$ra+14\n\tanda\t$rb+14\n\tsta\t$rd+14\n\tlda\t$ra+15\n\tanda\t$rb+15\n\tsta\t$rd+15", []>;
def XORvm128 : Pseudo<(outs DPReg128:$rd), (ins DPReg128:$ra, DPReg128:$rb),
   "lda\t$ra\n\teora\t$rb\n\tsta\t$rd\n\tlda\t$ra+1\n\teora\t$rb+1\n\tsta\t$rd+1\n\t"
   "lda\t$ra+2\n\teora\t$rb+2\n\tsta\t$rd+2\n\tlda\t$ra+3\n\teora\t$rb+3\n\tsta\t$rd+3\n\t"
   "lda\t$ra+4\n\teora\t$rb+4\n\tsta\t$rd+4\n\tlda\t$ra+5\n\teora\t$rb+5\n\tsta\t$rd+5\n\t"
   "lda\t$ra+6\n\teora\t$rb+6\n\tsta\t$rd+6\n\tlda\t$ra+7\n\teora\t$rb+7\n\tsta\t$rd+7\n\t"
   "lda\t$ra+8\n\teora\t$rb+8\n\tsta\t$rd+8\n\tlda\t$ra+9\n\teora\t$rb+9\n\tsta\t$rd+9\n\t"
   "lda\t$ra+10\n\teora\t$rb+10\n\tsta\t$rd+10\n\tlda\t$ra+11\n\teora\t$rb+11\n\tsta\t$rd+11\n\t"
   "lda\t$ra+12\n\teora\t$rb+12\n\tsta\t$rd+12\n\tlda\t$ra+13\n\teora\t$rb+13\n\tsta\t$rd+13\n\t"
   "lda\t$ra+14\n\teora\t$rb+14\n\tsta\t$rd+14\n\tlda\t$ra+15\n\teora\t$rb+15\n\tsta\t$rd+15", []>;
// Sign-extend i64 -> i128: low qword = value, high qword = sign of input MSB.
def SEXTvm128 : Pseudo<(outs DPReg128:$rd), (ins DPReg64:$ra),
   "ldd\t$ra\n\tstd\t$rd+8\n\tldd\t$ra+2\n\tstd\t$rd+10\n\t"
   "ldd\t$ra+4\n\tstd\t$rd+12\n\tldd\t$ra+6\n\tstd\t$rd+14\n\t"
   "lda\t$ra\n\trola\n\tldd\t#0\n\tsbcb\t#0\n\tsbca\t#0\n\t"
   "std\t$rd\n\tstd\t$rd+2\n\tstd\t$rd+4\n\tstd\t$rd+6", []>;
// Zero-extend i64 -> i128: low qword = value, high qword = 0.
def ZEXTvm128 : Pseudo<(outs DPReg128:$rd), (ins DPReg64:$ra),
   "ldd\t$ra\n\tstd\t$rd+8\n\tldd\t$ra+2\n\tstd\t$rd+10\n\t"
   "ldd\t$ra+4\n\tstd\t$rd+12\n\tldd\t$ra+6\n\tstd\t$rd+14\n\t"
   "ldd\t#0\n\tstd\t$rd\n\tstd\t$rd+2\n\tstd\t$rd+4\n\tstd\t$rd+6", []>;

// 128-bit single-step shifts by 1 (mirror SHL1vm64 etc., 16 bytes). Copy then
// shift: left from the LSB (+15) up, logical/arith right from the MSB (+0) down.
def SHL1vm128 : Pseudo<(outs DPReg128:$rd), (ins DPReg128:$ra),
   "ldd\t$ra\n\tstd\t$rd\n\tldd\t$ra+2\n\tstd\t$rd+2\n\tldd\t$ra+4\n\tstd\t$rd+4\n\tldd\t$ra+6\n\tstd\t$rd+6\n\t"
   "ldd\t$ra+8\n\tstd\t$rd+8\n\tldd\t$ra+10\n\tstd\t$rd+10\n\tldd\t$ra+12\n\tstd\t$rd+12\n\tldd\t$ra+14\n\tstd\t$rd+14\n\t"
   "asl\t$rd+15\n\trol\t$rd+14\n\trol\t$rd+13\n\trol\t$rd+12\n\trol\t$rd+11\n\trol\t$rd+10\n\trol\t$rd+9\n\trol\t$rd+8\n\t"
   "rol\t$rd+7\n\trol\t$rd+6\n\trol\t$rd+5\n\trol\t$rd+4\n\trol\t$rd+3\n\trol\t$rd+2\n\trol\t$rd+1\n\trol\t$rd", []>;
def LSR1vm128 : Pseudo<(outs DPReg128:$rd), (ins DPReg128:$ra),
   "ldd\t$ra\n\tstd\t$rd\n\tldd\t$ra+2\n\tstd\t$rd+2\n\tldd\t$ra+4\n\tstd\t$rd+4\n\tldd\t$ra+6\n\tstd\t$rd+6\n\t"
   "ldd\t$ra+8\n\tstd\t$rd+8\n\tldd\t$ra+10\n\tstd\t$rd+10\n\tldd\t$ra+12\n\tstd\t$rd+12\n\tldd\t$ra+14\n\tstd\t$rd+14\n\t"
   "lsr\t$rd\n\tror\t$rd+1\n\tror\t$rd+2\n\tror\t$rd+3\n\tror\t$rd+4\n\tror\t$rd+5\n\tror\t$rd+6\n\tror\t$rd+7\n\t"
   "ror\t$rd+8\n\tror\t$rd+9\n\tror\t$rd+10\n\tror\t$rd+11\n\tror\t$rd+12\n\tror\t$rd+13\n\tror\t$rd+14\n\tror\t$rd+15", []>;
def ASR1vm128 : Pseudo<(outs DPReg128:$rd), (ins DPReg128:$ra),
   "ldd\t$ra\n\tstd\t$rd\n\tldd\t$ra+2\n\tstd\t$rd+2\n\tldd\t$ra+4\n\tstd\t$rd+4\n\tldd\t$ra+6\n\tstd\t$rd+6\n\t"
   "ldd\t$ra+8\n\tstd\t$rd+8\n\tldd\t$ra+10\n\tstd\t$rd+10\n\tldd\t$ra+12\n\tstd\t$rd+12\n\tldd\t$ra+14\n\tstd\t$rd+14\n\t"
   "asr\t$rd\n\tror\t$rd+1\n\tror\t$rd+2\n\tror\t$rd+3\n\tror\t$rd+4\n\tror\t$rd+5\n\tror\t$rd+6\n\tror\t$rd+7\n\t"
   "ror\t$rd+8\n\tror\t$rd+9\n\tror\t$rd+10\n\tror\t$rd+11\n\tror\t$rd+12\n\tror\t$rd+13\n\tror\t$rd+14\n\tror\t$rd+15", []>;
}

// Resident i128 load/store (split into eight 16-bit halves in C++).
let isPseudo = 1, isCodeGenOnly = 1, Defs = [D, CC] in {
let mayLoad = 1, canFoldAsLoad = 1 in
def MOV128rm : Pseudo<(outs GR128:$rd), (ins memsrc:$src), "", []>;
let mayStore = 1 in
def MOV128mr : Pseudo<(outs), (ins memdst:$dst, GR128:$rs), "", []>;
}

// i128 load/store through a runtime pointer (mirror PTRLD64/PTRST64, 16 bytes).
let Defs = [D, X, CC, WIN], isCodeGenOnly = 1 in {
def PTRLD128 : Pseudo<(outs DPReg128:$dst), (ins PtrImm:$addr),
   "ldx\t$addr\n\tjsr\t__mmr_win\n\t"
   "ldd\t,x\n\tstd\t$dst\n\tldd\t2,x\n\tstd\t$dst+2\n\t"
   "ldd\t4,x\n\tstd\t$dst+4\n\tldd\t6,x\n\tstd\t$dst+6\n\t"
   "ldd\t8,x\n\tstd\t$dst+8\n\tldd\t10,x\n\tstd\t$dst+10\n\t"
   "ldd\t12,x\n\tstd\t$dst+12\n\tldd\t14,x\n\tstd\t$dst+14", []>;
def PTRST128 : Pseudo<(outs), (ins PtrImm:$addr, DPReg128:$val),
   "ldx\t$addr\n\tjsr\t__mmr_win\n\t"
   "ldd\t$val\n\tstd\t,x\n\tldd\t$val+2\n\tstd\t2,x\n\t"
   "ldd\t$val+4\n\tstd\t4,x\n\tldd\t$val+6\n\tstd\t6,x\n\t"
   "ldd\t$val+8\n\tstd\t8,x\n\tldd\t$val+10\n\tstd\t10,x\n\t"
   "ldd\t$val+12\n\tstd\t12,x\n\tldd\t$val+14\n\tstd\t14,x", []>;
}

// An i128 constant is custom-lowered (LowerOperation) to a BUILD_PAIR of two
// i64 constants (each materialised by SETi64); recombine into the GR128.
def : Pat<(i128 (fr6809_buildpair GR64:$lo, GR64:$hi)),
          (REG_SEQUENCE GR128, GR64:$hi, sub_qword_hi, GR64:$lo, sub_qword_lo)>;
def : Pat<(add GR128:$a, GR128:$b), (ADDvm128 GR128:$a, GR128:$b)>;
def : Pat<(sub GR128:$a, GR128:$b), (SUBvm128 GR128:$a, GR128:$b)>;
def : Pat<(or  GR128:$a, GR128:$b), (ORvm128  GR128:$a, GR128:$b)>;
def : Pat<(and GR128:$a, GR128:$b), (ANDvm128 GR128:$a, GR128:$b)>;
def : Pat<(xor GR128:$a, GR128:$b), (XORvm128 GR128:$a, GR128:$b)>;
def : Pat<(i128 (sext   GR64:$a)), (SEXTvm128 GR64:$a)>;
def : Pat<(i128 (zext   GR64:$a)), (ZEXTvm128 GR64:$a)>;
def : Pat<(i128 (anyext GR64:$a)), (ZEXTvm128 GR64:$a)>;
// Multi-rung zero-extends (a narrow libcall result widened to a wide carrier,
// e.g. the i16 CTLZ/CTPOP count -> i64/i128). The combiner collapses a chain of
// zexts into one node, so compose the templates here.
def : Pat<(i64  (zext GR16:$a)), (ZEXTvm64 (ZEXTvm32 GR16:$a))>;
def : Pat<(i128 (zext GR32:$a)), (ZEXTvm128 (ZEXTvm64 GR32:$a))>;
def : Pat<(i128 (zext GR16:$a)), (ZEXTvm128 (ZEXTvm64 (ZEXTvm32 GR16:$a)))>;
// ...and the sign-extend rungs (a narrow value widened to i64/i128, e.g. an i32
// sign-extended to i128 in core's WidenTarget).
def : Pat<(i64  (sext GR16:$a)), (SEXTvm64 (SEXTvm32 GR16:$a))>;
def : Pat<(i128 (sext GR32:$a)), (SEXTvm128 (SEXTvm64 GR32:$a))>;
def : Pat<(i128 (sext GR16:$a)), (SEXTvm128 (SEXTvm64 (SEXTvm32 GR16:$a)))>;
// any-extend rungs reuse the zero-extend templates (the extra bits are unused).
def : Pat<(i64  (anyext GR16:$a)), (ZEXTvm64 (ZEXTvm32 GR16:$a))>;
def : Pat<(i128 (anyext GR32:$a)), (ZEXTvm128 (ZEXTvm64 GR32:$a))>;
def : Pat<(i128 (anyext GR16:$a)), (ZEXTvm128 (ZEXTvm64 (ZEXTvm32 GR16:$a)))>;
// Wide sign_extend_inreg: sign-extend the low dword's relevant part, then widen
// up the rungs. The low dword is reached with a single (composed) subreg index.
def : Pat<(sext_inreg GR64:$a, i8),
          (SEXTvm64 (SEXTINR8vm32  (EXTRACT_SUBREG GR64:$a, sub_dword_lo)))>;
def : Pat<(sext_inreg GR64:$a, i16),
          (SEXTvm64 (SEXTINR16vm32 (EXTRACT_SUBREG GR64:$a, sub_dword_lo)))>;
def : Pat<(sext_inreg GR64:$a, i32),
          (SEXTvm64 (EXTRACT_SUBREG GR64:$a, sub_dword_lo))>;
def : Pat<(sext_inreg GR128:$a, i8),
          (SEXTvm128 (SEXTvm64 (SEXTINR8vm32
            (EXTRACT_SUBREG GR128:$a, sub_qword_lodword))))>;
def : Pat<(sext_inreg GR128:$a, i16),
          (SEXTvm128 (SEXTvm64 (SEXTINR16vm32
            (EXTRACT_SUBREG GR128:$a, sub_qword_lodword))))>;
def : Pat<(sext_inreg GR128:$a, i32),
          (SEXTvm128 (SEXTvm64 (EXTRACT_SUBREG GR128:$a, sub_qword_lodword)))>;
def : Pat<(sext_inreg GR128:$a, i64),
          (SEXTvm128 (EXTRACT_SUBREG GR128:$a, sub_qword_lo))>;
// Constant-count i128 shifts: LowerShifts chains these single-step nodes.
def : Pat<(FR6809rla  GR128:$rs), (SHL1vm128 GR128:$rs)>;
def : Pat<(FR6809rrcl GR128:$rs), (LSR1vm128 GR128:$rs)>;
def : Pat<(FR6809rra  GR128:$rs), (ASR1vm128 GR128:$rs)>;
def : Pat<(i64 (trunc GR128:$a)), (EXTRACT_SUBREG GR128:$a, sub_qword_lo)>;
def : Pat<(i128 (load addr:$src)),      (MOV128rm addr:$src)>;
def : Pat<(store GR128:$rs, addr:$dst), (MOV128mr addr:$dst, GR128:$rs)>;
def : Pat<(i128 (load GR32:$addr)),       (PTRLD128 GR32:$addr)>;
def : Pat<(store GR128:$val, GR32:$addr), (PTRST128 GR32:$addr, GR128:$val)>;

// Shifts by a variable count: one template with its own loop, the count in A (2026-12-31; it was a loop of single-step
// templates, everything through the direct page at every step). Eight or more go a byte at a time first.
// The `*+n` count bytes: every line with an operand is 2, the others 1. Keep the first `*` a forward
// skip (FR6809AsmPeephole leaves what follows it alone).
let Defs = [D, CC], isCodeGenOnly = 1 in {
def Shl8 : Pseudo<(outs DPReg8:$rd), (ins DPReg8:$rs, DPReg8:$cnt), // 12 bytes
   "ldb\t$rs\n\tlda\t$cnt\n\tbeq\t*+6\n\taslb\n\tdeca\n\tbne\t*-2\n\tstb\t$rd",
   [(set DPReg8:$rd, (shl DPReg8:$rs, DPReg8:$cnt))]>;
def Srl8 : Pseudo<(outs DPReg8:$rd), (ins DPReg8:$rs, DPReg8:$cnt), // 12 bytes
   "ldb\t$rs\n\tlda\t$cnt\n\tbeq\t*+6\n\tlsrb\n\tdeca\n\tbne\t*-2\n\tstb\t$rd",
   [(set DPReg8:$rd, (srl DPReg8:$rs, DPReg8:$cnt))]>;
def Sra8 : Pseudo<(outs DPReg8:$rd), (ins DPReg8:$rs, DPReg8:$cnt), // 12 bytes
   "ldb\t$rs\n\tlda\t$cnt\n\tbeq\t*+6\n\tasrb\n\tdeca\n\tbne\t*-2\n\tstb\t$rd",
   [(set DPReg8:$rd, (sra DPReg8:$rs, DPReg8:$cnt))]>;
let Constraints = "@earlyclobber $rd" in
def Shl16 : Pseudo<(outs DPReg16:$rd), (ins DPReg16:$rs, DPReg8:$cnt), // 32 bytes
   "lda\t$cnt\n\tsuba\t#8\n\tblo\t*+9\n\tldb\t$rs+1\n\tstb\t$rd\n\tclrb\n\tbra\t*+10\n\tldb\t$rs\n\t"
   "stb\t$rd\n\tldb\t$rs+1\n\tadda\t#8\n\ttsta\n\tbeq\t*+8\n\taslb\n\trol\t$rd\n\tdeca\n\tbne\t*-4\n\t"
   "stb\t$rd+1",
   [(set DPReg16:$rd, (shl DPReg16:$rs, DPReg8:$cnt))]>;
let Constraints = "@earlyclobber $rd" in
def Srl16 : Pseudo<(outs DPReg16:$rd), (ins DPReg16:$rs, DPReg8:$cnt), // 31 bytes
   "lda\t$cnt\n\tsuba\t#8\n\tblo\t*+8\n\tclr\t$rd\n\tldb\t$rs\n\tbra\t*+10\n\tldb\t$rs\n\tstb\t$rd\n\t"
   "ldb\t$rs+1\n\tadda\t#8\n\ttsta\n\tbeq\t*+8\n\tlsr\t$rd\n\trorb\n\tdeca\n\tbne\t*-4\n\t"
   "stb\t$rd+1",
   [(set DPReg16:$rd, (srl DPReg16:$rs, DPReg8:$cnt))]>;
let Constraints = "@earlyclobber $rd" in
def Sra16 : Pseudo<(outs DPReg16:$rd), (ins DPReg16:$rs, DPReg8:$cnt), // 35 bytes
   "lda\t$cnt\n\tsuba\t#8\n\tblo\t*+12\n\tclr\t$rd\n\tldb\t$rs\n\tbpl\t*+4\n\tcom\t$rd\n\tbra\t*+10\n\t"
   "ldb\t$rs\n\tstb\t$rd\n\tldb\t$rs+1\n\tadda\t#8\n\ttsta\n\tbeq\t*+8\n\tasr\t$rd\n\trorb\n\tdeca\n\t"
   "bne\t*-4\n\tstb\t$rd+1",
   [(set DPReg16:$rd, (sra DPReg16:$rs, DPReg8:$cnt))]>;
let Constraints = "@earlyclobber $rd,$rd = $rs" in
def Shl32 : Pseudo<(outs DPReg32:$rd), (ins DPReg32:$rs, DPReg8:$cnt), // 37 bytes
   "lda\t$cnt\n\tsuba\t#8\n\tblo\t*+18\n\tldb\t$rd+1\n\tstb\t$rd\n\tldb\t$rd+2\n\tstb\t$rd+1\n\t"
   "ldb\t$rd+3\n\tstb\t$rd+2\n\tclr\t$rd+3\n\tbra\t*-18\n\tadda\t#8\n\tbeq\t*+13\n\tasl\t$rd+3\n\t"
   "rol\t$rd+2\n\trol\t$rd+1\n\trol\t$rd\n\tdeca\n\tbne\t*-9",
   [(set DPReg32:$rd, (shl DPReg32:$rs, DPReg8:$cnt))]>;
let Constraints = "@earlyclobber $rd,$rd = $rs" in
def Srl32 : Pseudo<(outs DPReg32:$rd), (ins DPReg32:$rs, DPReg8:$cnt), // 37 bytes
   "lda\t$cnt\n\tsuba\t#8\n\tblo\t*+18\n\tldb\t$rd+2\n\tstb\t$rd+3\n\tldb\t$rd+1\n\tstb\t$rd+2\n\t"
   "ldb\t$rd\n\tstb\t$rd+1\n\tclr\t$rd\n\tbra\t*-18\n\tadda\t#8\n\tbeq\t*+13\n\tlsr\t$rd\n\t"
   "ror\t$rd+1\n\tror\t$rd+2\n\tror\t$rd+3\n\tdeca\n\tbne\t*-9",
   [(set DPReg32:$rd, (srl DPReg32:$rs, DPReg8:$cnt))]>;
let Constraints = "@earlyclobber $rd,$rd = $rs" in
def Sra32 : Pseudo<(outs DPReg32:$rd), (ins DPReg32:$rs, DPReg8:$cnt), // 42 bytes
   "lda\t$cnt\n\tsuba\t#8\n\tblo\t*+23\n\tldb\t$rd+2\n\tstb\t$rd+3\n\tldb\t$rd+1\n\tstb\t$rd+2\n\t"
   "ldb\t$rd\n\tstb\t$rd+1\n\tclr\t$rd\n\ttstb\n\tbpl\t*+4\n\tcom\t$rd\n\tbra\t*-23\n\tadda\t#8\n\t"
   "beq\t*+13\n\tasr\t$rd\n\tror\t$rd+1\n\tror\t$rd+2\n\tror\t$rd+3\n\tdeca\n\tbne\t*-9",
   [(set DPReg32:$rd, (sra DPReg32:$rs, DPReg8:$cnt))]>;
let Constraints = "@earlyclobber $rd,$rd = $rs" in
def Shl64 : Pseudo<(outs DPReg64:$rd), (ins DPReg64:$rs, DPReg8:$cnt), // 61 bytes
   "lda\t$cnt\n\tsuba\t#8\n\tblo\t*+34\n\tldb\t$rd+1\n\tstb\t$rd\n\tldb\t$rd+2\n\tstb\t$rd+1\n\t"
   "ldb\t$rd+3\n\tstb\t$rd+2\n\tldb\t$rd+4\n\tstb\t$rd+3\n\tldb\t$rd+5\n\tstb\t$rd+4\n\tldb\t$rd+6\n\t"
   "stb\t$rd+5\n\tldb\t$rd+7\n\tstb\t$rd+6\n\tclr\t$rd+7\n\tbra\t*-34\n\tadda\t#8\n\tbeq\t*+21\n\t"
   "asl\t$rd+7\n\trol\t$rd+6\n\trol\t$rd+5\n\trol\t$rd+4\n\trol\t$rd+3\n\trol\t$rd+2\n\trol\t$rd+1\n\t"
   "rol\t$rd\n\tdeca\n\tbne\t*-17",
   [(set DPReg64:$rd, (shl DPReg64:$rs, DPReg8:$cnt))]>;
let Constraints = "@earlyclobber $rd,$rd = $rs" in
def Srl64 : Pseudo<(outs DPReg64:$rd), (ins DPReg64:$rs, DPReg8:$cnt), // 61 bytes
   "lda\t$cnt\n\tsuba\t#8\n\tblo\t*+34\n\tldb\t$rd+6\n\tstb\t$rd+7\n\tldb\t$rd+5\n\tstb\t$rd+6\n\t"
   "ldb\t$rd+4\n\tstb\t$rd+5\n\tldb\t$rd+3\n\tstb\t$rd+4\n\tldb\t$rd+2\n\tstb\t$rd+3\n\tldb\t$rd+1\n\t"
   "stb\t$rd+2\n\tldb\t$rd\n\tstb\t$rd+1\n\tclr\t$rd\n\tbra\t*-34\n\tadda\t#8\n\tbeq\t*+21\n\t"
   "lsr\t$rd\n\tror\t$rd+1\n\tror\t$rd+2\n\tror\t$rd+3\n\tror\t$rd+4\n\tror\t$rd+5\n\tror\t$rd+6\n\t"
   "ror\t$rd+7\n\tdeca\n\tbne\t*-17",
   [(set DPReg64:$rd, (srl DPReg64:$rs, DPReg8:$cnt))]>;
let Constraints = "@earlyclobber $rd,$rd = $rs" in
def Sra64 : Pseudo<(outs DPReg64:$rd), (ins DPReg64:$rs, DPReg8:$cnt), // 66 bytes
   "lda\t$cnt\n\tsuba\t#8\n\tblo\t*+39\n\tldb\t$rd+6\n\tstb\t$rd+7\n\tldb\t$rd+5\n\tstb\t$rd+6\n\t"
   "ldb\t$rd+4\n\tstb\t$rd+5\n\tldb\t$rd+3\n\tstb\t$rd+4\n\tldb\t$rd+2\n\tstb\t$rd+3\n\tldb\t$rd+1\n\t"
   "stb\t$rd+2\n\tldb\t$rd\n\tstb\t$rd+1\n\tclr\t$rd\n\ttstb\n\tbpl\t*+4\n\tcom\t$rd\n\tbra\t*-39\n\t"
   "adda\t#8\n\tbeq\t*+21\n\tasr\t$rd\n\tror\t$rd+1\n\tror\t$rd+2\n\tror\t$rd+3\n\tror\t$rd+4\n\t"
   "ror\t$rd+5\n\tror\t$rd+6\n\tror\t$rd+7\n\tdeca\n\tbne\t*-17",
   [(set DPReg64:$rd, (sra DPReg64:$rs, DPReg8:$cnt))]>;
}

// Single-step 8/16-bit shifts as direct-page VM templates. LowerShifts expands
// a constant-count shift into a chain of these (RLA left, RRCL logical right,
// RRA arithmetic right). Big-endian: $rd = high byte, $rd+1 = low byte.
let Defs = [D, CC], isCodeGenOnly = 1 in {
def SHL1vm16 : Pseudo<(outs DPReg16:$rd), (ins DPReg16:$rs),
   "ldd\t$rs\n\tstd\t$rd\n\tasl\t$rd+1\n\trol\t$rd", []>;
def LSR1vm16 : Pseudo<(outs DPReg16:$rd), (ins DPReg16:$rs),
   "ldd\t$rs\n\tstd\t$rd\n\tlsr\t$rd\n\tror\t$rd+1", []>;
def ASR1vm16 : Pseudo<(outs DPReg16:$rd), (ins DPReg16:$rs),
   "ldd\t$rs\n\tstd\t$rd\n\tasr\t$rd\n\tror\t$rd+1", []>;
}
let Defs = [B, CC], isCodeGenOnly = 1 in {
def SHL1vm8 : Pseudo<(outs DPReg8:$rd), (ins DPReg8:$rs),
   "ldb\t$rs\n\tstb\t$rd\n\tasl\t$rd", []>;
def LSR1vm8 : Pseudo<(outs DPReg8:$rd), (ins DPReg8:$rs),
   "ldb\t$rs\n\tstb\t$rd\n\tlsr\t$rd", []>;
def ASR1vm8 : Pseudo<(outs DPReg8:$rd), (ins DPReg8:$rs),
   "ldb\t$rs\n\tstb\t$rd\n\tasr\t$rd", []>;
}
let Defs = [D, CC], isCodeGenOnly = 1 in
foreach K = 1-6 in {
def SHLK16_#K : Pseudo<(outs DPReg16:$rd), (ins DPReg16:$rs),
   !strconcat("ldd\t$rs", !foldl("", !range(K), acc, i, !strconcat(acc, "\n\taslb\n\trola")), "\n\tstd\t$rd"), []>;
def SRLK16_#K : Pseudo<(outs DPReg16:$rd), (ins DPReg16:$rs),
   !strconcat("ldd\t$rs", !foldl("", !range(K), acc, i, !strconcat(acc, "\n\tlsra\n\trorb")), "\n\tstd\t$rd"), []>;
def SRAK16_#K : Pseudo<(outs DPReg16:$rd), (ins DPReg16:$rs),
   !strconcat("ldd\t$rs", !foldl("", !range(K), acc, i, !strconcat(acc, "\n\tasra\n\trorb")), "\n\tstd\t$rd"), []>;
}
// i32 by 1-7 (2026-12-19): one word stays in D, the other is rotated in the DP. (The single-step chain copied
// all four bytes and did four read-modify-writes per bit.)
let Defs = [D, CC], isCodeGenOnly = 1 in
foreach K = 1-6 in {
def SHLK32_#K : Pseudo<(outs DPReg32:$rd), (ins DPReg32:$rs),
   !strconcat("ldd\t$rs\n\tstd\t$rd\n\tldd\t$rs+2",
              !foldl("", !range(K), acc, i, !strconcat(acc, "\n\taslb\n\trola\n\trol\t$rd+1\n\trol\t$rd")),
              "\n\tstd\t$rd+2"), []>;
def SRLK32_#K : Pseudo<(outs DPReg32:$rd), (ins DPReg32:$rs),
   !strconcat("ldd\t$rs+2\n\tstd\t$rd+2\n\tldd\t$rs",
              !foldl("", !range(K), acc, i, !strconcat(acc, "\n\tlsra\n\trorb\n\tror\t$rd+2\n\tror\t$rd+3")),
              "\n\tstd\t$rd"), []>;
def SRAK32_#K : Pseudo<(outs DPReg32:$rd), (ins DPReg32:$rs),
   !strconcat("ldd\t$rs+2\n\tstd\t$rd+2\n\tldd\t$rs",
              !foldl("", !range(K), acc, i, !strconcat(acc, "\n\tasra\n\trorb\n\tror\t$rd+2\n\tror\t$rd+3")),
              "\n\tstd\t$rd"), []>;
}
// By 7: one step the other way and one byte over (2026-12-21; GETARG_A of Lua). lda / ldb / ldd leave C alone.
let Defs = [D, CC], isCodeGenOnly = 1 in {
def SHLK16_7 : Pseudo<(outs DPReg16:$rd), (ins DPReg16:$rs), "ldd\t$rs\n\tlsra\n\trorb\n\ttfr\tb,a\n\tldb\t#0\n\trorb\n\tstd\t$rd", []>;
def SRLK16_7 : Pseudo<(outs DPReg16:$rd), (ins DPReg16:$rs), "ldd\t$rs\n\taslb\n\trola\n\ttfr\ta,b\n\tlda\t#0\n\trola\n\tstd\t$rd", []>;
def SRAK16_7 : Pseudo<(outs DPReg16:$rd), (ins DPReg16:$rs), "ldd\t$rs\n\taslb\n\trola\n\ttfr\ta,b\n\tlda\t#0\n\tsbca\t#0\n\tstd\t$rd", []>;
def SHLK32_7 : Pseudo<(outs DPReg32:$rd), (ins DPReg32:$rs),
   "lda\t$rs\n\tlsra\n\tldd\t$rs+1\n\trora\n\trorb\n\tstd\t$rd+0\n\tlda\t$rs+3\n\tldb\t#0\n\trora\n\trorb\n\tstd\t$rd+2", []>;
def SRLK32_7 : Pseudo<(outs DPReg32:$rd), (ins DPReg32:$rs),
   "ldd\t$rs+2\n\taslb\n\trola\n\tsta\t$rd+3\n\tldd\t$rs+0\n\trolb\n\trola\n\tstd\t$rd+1\n\tldb\t#0\n\trolb\n\tstb\t$rd", []>;
def SRAK32_7 : Pseudo<(outs DPReg32:$rd), (ins DPReg32:$rs),
   "ldd\t$rs+2\n\taslb\n\trola\n\tsta\t$rd+3\n\tldd\t$rs+0\n\trolb\n\trola\n\tstd\t$rd+1\n\tldb\t#0\n\tsbcb\t#0\n\tstb\t$rd", []>;
def SHLK64_7 : Pseudo<(outs DPReg64:$rd), (ins DPReg64:$rs),
   "lda\t$rs\n\tlsra\n\tldd\t$rs+1\n\trora\n\trorb\n\tstd\t$rd+0\n\tldd\t$rs+3\n\trora\n\trorb\n\tstd\t$rd+2\n\tldd\t$rs+5\n\trora\n\trorb\n\tstd\t$rd+4\n\tlda\t$rs+7\n\tldb\t#0\n\trora\n\trorb\n\tstd\t$rd+6", []>;
def SRLK64_7 : Pseudo<(outs DPReg64:$rd), (ins DPReg64:$rs),
   "ldd\t$rs+6\n\taslb\n\trola\n\tsta\t$rd+7\n\tldd\t$rs+4\n\trolb\n\trola\n\tstd\t$rd+5\n\tldd\t$rs+2\n\trolb\n\trola\n\tstd\t$rd+3\n\tldd\t$rs+0\n\trolb\n\trola\n\tstd\t$rd+1\n\tldb\t#0\n\trolb\n\tstb\t$rd", []>;
def SRAK64_7 : Pseudo<(outs DPReg64:$rd), (ins DPReg64:$rs),
   "ldd\t$rs+6\n\taslb\n\trola\n\tsta\t$rd+7\n\tldd\t$rs+4\n\trolb\n\trola\n\tstd\t$rd+5\n\tldd\t$rs+2\n\trolb\n\trola\n\tstd\t$rd+3\n\tldd\t$rs+0\n\trolb\n\trola\n\tstd\t$rd+1\n\tldb\t#0\n\tsbcb\t#0\n\tstb\t$rd", []>;
}
let Defs = [D, CC], isCodeGenOnly = 1 in
foreach K = 1-6 in {
def SHLK64_#K : Pseudo<(outs DPReg64:$rd), (ins DPReg64:$rs),
   !strconcat("ldd\t$rs+0\n\tstd\t$rd+0\n\tldd\t$rs+2\n\tstd\t$rd+2\n\tldd\t$rs+4\n\tstd\t$rd+4\n\tldd\t$rs+6",
              !foldl("", !range(K), acc, i, !strconcat(acc, "\n\taslb\n\trola\n\trol\t$rd+5\n\trol\t$rd+4\n\trol\t$rd+3\n\trol\t$rd+2\n\trol\t$rd+1\n\trol\t$rd+0")),
              "\n\tstd\t$rd+6"), []>;
def SRLK64_#K : Pseudo<(outs DPReg64:$rd), (ins DPReg64:$rs),
   !strconcat("ldd\t$rs+2\n\tstd\t$rd+2\n\tldd\t$rs+4\n\tstd\t$rd+4\n\tldd\t$rs+6\n\tstd\t$rd+6\n\tldd\t$rs",
              !foldl("", !range(K), acc, i, !strconcat(acc, "\n\tlsra\n\trorb\n\tror\t$rd+2\n\tror\t$rd+3\n\tror\t$rd+4\n\tror\t$rd+5\n\tror\t$rd+6\n\tror\t$rd+7")),
              "\n\tstd\t$rd"), []>;
def SRAK64_#K : Pseudo<(outs DPReg64:$rd), (ins DPReg64:$rs),
   !strconcat("ldd\t$rs+2\n\tstd\t$rd+2\n\tldd\t$rs+4\n\tstd\t$rd+4\n\tldd\t$rs+6\n\tstd\t$rd+6\n\tldd\t$rs",
              !foldl("", !range(K), acc, i, !strconcat(acc, "\n\tasra\n\trorb\n\tror\t$rd+2\n\tror\t$rd+3\n\tror\t$rd+4\n\tror\t$rd+5\n\tror\t$rd+6\n\tror\t$rd+7")),
              "\n\tstd\t$rd"), []>;
}
foreach K = 1-7 in {
def : Pat<(FR6809shlk GR64:$a, (i8 K)), (!cast<Instruction>("SHLK64_"#K) GR64:$a)>;
def : Pat<(FR6809srlk GR64:$a, (i8 K)), (!cast<Instruction>("SRLK64_"#K) GR64:$a)>;
def : Pat<(FR6809srak GR64:$a, (i8 K)), (!cast<Instruction>("SRAK64_"#K) GR64:$a)>;
def : Pat<(FR6809shlk GR32:$a, (i8 K)), (!cast<Instruction>("SHLK32_"#K) GR32:$a)>;
def : Pat<(FR6809srlk GR32:$a, (i8 K)), (!cast<Instruction>("SRLK32_"#K) GR32:$a)>;
def : Pat<(FR6809srak GR32:$a, (i8 K)), (!cast<Instruction>("SRAK32_"#K) GR32:$a)>;
def : Pat<(FR6809shlk GR16:$a, (i8 K)), (!cast<Instruction>("SHLK16_"#K) GR16:$a)>;
def : Pat<(FR6809srlk GR16:$a, (i8 K)), (!cast<Instruction>("SRLK16_"#K) GR16:$a)>;
def : Pat<(FR6809srak GR16:$a, (i8 K)), (!cast<Instruction>("SRAK16_"#K) GR16:$a)>;
}
def : Pat<(FR6809rla  GR16:$rs), (SHL1vm16 GR16:$rs)>;
def : Pat<(FR6809rrcl GR16:$rs), (LSR1vm16 GR16:$rs)>;
def : Pat<(FR6809rra  GR16:$rs), (ASR1vm16 GR16:$rs)>;
def : Pat<(FR6809rla  GR8:$rs),  (SHL1vm8  GR8:$rs)>;
def : Pat<(FR6809rrcl GR8:$rs),  (LSR1vm8  GR8:$rs)>;
def : Pat<(FR6809rra  GR8:$rs),  (ASR1vm8  GR8:$rs)>;

// i8->i16 sign/zero extension and i16 byte-swap as direct-page VM templates
// (real 6809: sex / clra / exg a,b), replacing the old MSP430 sxt/mov.b/swpb
// which also leaked the MSP430 register model (`sxt r0`, `mov.b r2,r2`).
let Defs = [D, CC], isCodeGenOnly = 1 in {
// sign-extend the low byte (big-endian: $rs+1) of an i16 to i16.
def SEXi16  : Pseudo<(outs DPReg16:$rd), (ins DPReg16:$rs),
   "ldb\t$rs+1\n\tsex\n\tstd\t$rd", []>;
// zero-extend an 8-bit imaginary register to i16.
def ZEXrr16 : Pseudo<(outs DPReg16:$rd), (ins DPReg8:$rs),
   "ldb\t$rs\n\tclra\n\tstd\t$rd", []>;
// zero-extend a byte loaded from a resident address (stack slot / global).
let mayLoad = 1 in
def ZEXrm16 : Pseudo<(outs DPReg16:$rd), (ins memsrc:$src),
   "ldb\t$src\n\tclra\n\tstd\t$rd", []>;
// swap the two bytes of an i16.
def BSWAP16 : Pseudo<(outs DPReg16:$rd), (ins DPReg16:$rs),
   "ldd\t$rs\n\texg\ta,b\n\tstd\t$rd", []>;
}
def : Pat<(sext_inreg GR16:$rs, i8),      (SEXi16  GR16:$rs)>;
def : Pat<(i16 (zext GR8:$rs)),           (ZEXrr16 GR8:$rs)>;
def : Pat<(i16 (zext (trunc GR16:$rs))),  (ZEXrr16 (EXTRACT_SUBREG GR16:$rs, sub_lo))>;
def : Pat<(zextloadi16i8 addr:$src),      (ZEXrm16 addr:$src)>;
def : Pat<(i16 (bswap GR16:$rs)),         (BSWAP16 GR16:$rs)>;
// 32-bit single-step shifts: LowerShifts chains these for a constant i32 count.
def : Pat<(FR6809rla  GR32:$rs), (SHL1vm32 GR32:$rs)>;
def : Pat<(FR6809rrcl GR32:$rs), (LSR1vm32 GR32:$rs)>;
def : Pat<(FR6809rra  GR32:$rs), (ASR1vm32 GR32:$rs)>;
// `add GR32, imm` (constant-offset GEP) composes: the constant selects to
// SETi32 (-> GR32) and ADDvm32 adds it -- no dedicated immediate template.
def : Pat<(i32 (sext GR16:$a)),   (SEXTvm32 GR16:$a)>;
def : Pat<(i32 (zext GR16:$a)),   (ZEXTvm32 GR16:$a)>;
def : Pat<(i32 (anyext GR16:$a)), (ZEXTvm32 GR16:$a)>;
// i8 -> i32 widening of a register value (not a load): widen i8->i16 then
// i16->i32 with the VM templates. (zext/anyext via clra; sext via sex.)
def : Pat<(i32 (zext   GR8:$a)), (ZEXTvm32 (ZEXrr16 GR8:$a))>;
def : Pat<(i32 (anyext GR8:$a)), (ZEXTvm32 (ZEXrr16 GR8:$a))>;
def : Pat<(i32 (sext   GR8:$a)), (SEXTvm32 (SEXi16 (ZEXrr16 GR8:$a)))>;
// i8 -> i64/i128: same i8->i16->i32 widening, then the i64/i128 rungs. A bare
// i8->i64 zero_extend reaches isel when the i8 is an AssertZext-i1 bool the
// combiner left un-split (e.g. `(uint64_t)(bool)` in SoftFloat's roundPack).
def : Pat<(i64  (zext   GR8:$a)), (ZEXTvm64 (ZEXTvm32 (ZEXrr16 GR8:$a)))>;
def : Pat<(i128 (zext   GR8:$a)), (ZEXTvm128 (ZEXTvm64 (ZEXTvm32 (ZEXrr16 GR8:$a))))>;
def : Pat<(i64  (anyext GR8:$a)), (ZEXTvm64 (ZEXTvm32 (ZEXrr16 GR8:$a)))>;
def : Pat<(i128 (anyext GR8:$a)), (ZEXTvm128 (ZEXTvm64 (ZEXTvm32 (ZEXrr16 GR8:$a))))>;
def : Pat<(i64  (sext   GR8:$a)), (SEXTvm64 (SEXTvm32 (SEXi16 (ZEXrr16 GR8:$a))))>;
def : Pat<(i128 (sext   GR8:$a)),
          (SEXTvm128 (SEXTvm64 (SEXTvm32 (SEXi16 (ZEXrr16 GR8:$a)))))>;

// i32 constant-count shifts (GEP scale factors and general `long` shifts) go
// through LowerShifts, which chains the single-step RLA/RRCL/RRA templates
// above -- so no dedicated shl-by-N patterns are needed here.

let Defs = [B, CC], isCodeGenOnly = 1 in {
def ADDvm8 : Pseudo<(outs DPReg8:$rd), (ins DPReg8:$ra, DPReg8:$rb),
                    "ldb\t$ra\n\taddb\t$rb\n\tstb\t$rd", []>;
def SUBvm8 : Pseudo<(outs DPReg8:$rd), (ins DPReg8:$ra, DPReg8:$rb),
                    "ldb\t$ra\n\tsubb\t$rb\n\tstb\t$rd", []>;
def ANDvm8 : Pseudo<(outs DPReg8:$rd), (ins DPReg8:$ra, DPReg8:$rb),
                    "ldb\t$ra\n\tandb\t$rb\n\tstb\t$rd", []>;
def ORvm8  : Pseudo<(outs DPReg8:$rd), (ins DPReg8:$ra, DPReg8:$rb),
                    "ldb\t$ra\n\torb\t$rb\n\tstb\t$rd", []>;
def XORvm8 : Pseudo<(outs DPReg8:$rd), (ins DPReg8:$ra, DPReg8:$rb),
                    "ldb\t$ra\n\teorb\t$rb\n\tstb\t$rd", []>;
}
def : Pat<(add GR8:$a, GR8:$b), (ADDvm8 GR8:$a, GR8:$b)>;
def : Pat<(sub GR8:$a, GR8:$b), (SUBvm8 GR8:$a, GR8:$b)>;
def : Pat<(and GR8:$a, GR8:$b), (ANDvm8 GR8:$a, GR8:$b)>;
def : Pat<(or  GR8:$a, GR8:$b), (ORvm8  GR8:$a, GR8:$b)>;
def : Pat<(xor GR8:$a, GR8:$b), (XORvm8 GR8:$a, GR8:$b)>;

// 16-bit logic has no single 6809 instruction (AND/OR/EOR act on A/B only), so
// it is decomposed into two 8-bit ops on the high and low bytes of the
// imaginary registers, reusing the 8-bit VM templates.
class LogicI16<SDPatternOperator node, Instruction op8>
  : Pat<(node GR16:$a, GR16:$b),
        (REG_SEQUENCE GR16,
          (op8 (EXTRACT_SUBREG GR16:$a, sub_hi),
               (EXTRACT_SUBREG GR16:$b, sub_hi)), sub_hi,
          (op8 (EXTRACT_SUBREG GR16:$a, sub_lo),
               (EXTRACT_SUBREG GR16:$b, sub_lo)), sub_lo)>;
def : LogicI16<and, ANDvm8>;
def : LogicI16<or,  ORvm8>;
def : LogicI16<xor, XORvm8>;

// VM comparisons: load the first operand into the accumulator scratch and
// compare against the second (DP slot or immediate); only CC is produced.
let isCodeGenOnly = 1, Defs = [D, CC] in {
def CMPvm16  : Pseudo<(outs), (ins DPReg16:$a, DPReg16:$b),
                      "ldd\t$a\n\tcmpd\t$b", []>;
def CMPvm16i : Pseudo<(outs), (ins DPReg16:$a, i16imm:$imm),
                      "ldd\t$a\n\tcmpd\t$imm", []>;
}
let isCodeGenOnly = 1, Defs = [B, CC] in {
def CMPvm8  : Pseudo<(outs), (ins DPReg8:$a, DPReg8:$b),
                     "ldb\t$a\n\tcmpb\t$b", []>;
def CMPvm8i : Pseudo<(outs), (ins DPReg8:$a, i8imm:$imm),
                     "ldb\t$a\n\tcmpb\t$imm", []>;
// 8-bit subtract-immediate VM template (the variable-shift inserter uses it to
// decrement the loop counter; sets CC for the loop branch).
def SUBvm8i : Pseudo<(outs DPReg8:$rd), (ins DPReg8:$rs, i8imm:$imm),
                     "ldb\t$rs\n\tsubb\t$imm\n\tstb\t$rd", []>;
}
def : Pat<(FR6809cmp GR16:$a, GR16:$b),  (CMPvm16  GR16:$a, GR16:$b)>;
def : Pat<(FR6809cmp GR16:$a, imm:$b),   (CMPvm16i GR16:$a, imm:$b)>;
def : Pat<(FR6809cmp GR8:$a, GR8:$b),    (CMPvm8   GR8:$a, GR8:$b)>;
def : Pat<(FR6809cmp GR8:$a, imm:$b),    (CMPvm8i  GR8:$a, imm:$b)>;

// Fused compare+branch (see SDT_FR6809CmpBr / FR6809cmpbr above for the
// rationale). One MachineInstr, so nothing can be scheduled or spill-inserted
// between the compare and the branch that consumes its CC -- expandPostRAPseudo
// (FR6809InstrInfo.cpp) splits each of these into the equivalent CMPvm*/JCC
// pair, but only after register allocation has fully finished.
let isBranch = 1, isTerminator = 1, isCodeGenOnly = 1, isPseudo = 1,
    Defs = [D, CC] in {
def CMPBR16  : Pseudo<(outs), (ins DPReg16:$a, DPReg16:$b, cc:$cond,
                                   jmptarget:$dst), "", []>;
def CMPBR16i : Pseudo<(outs), (ins DPReg16:$a, i16imm:$imm, cc:$cond,
                                   jmptarget:$dst), "", []>;
def CMPBR32  : Pseudo<(outs), (ins DPReg32:$a, DPReg32:$b, cc:$cond,
                                   jmptarget:$dst), "", []>;
def CMPBR64  : Pseudo<(outs), (ins DPReg64:$a, DPReg64:$b, cc:$cond,
                                   jmptarget:$dst), "", []>;
def CMPBR64i : Pseudo<(outs), (ins DPReg64:$a, i64imm:$imm, cc:$cond,
                                   jmptarget:$dst), "", []>;
def CMPBR32i : Pseudo<(outs), (ins DPReg32:$a, i32imm:$imm, cc:$cond,
                                   jmptarget:$dst), "", []>;
}
let isBranch = 1, isTerminator = 1, isCodeGenOnly = 1, isPseudo = 1,
    Defs = [B, CC] in {
def CMPBR8  : Pseudo<(outs), (ins DPReg8:$a, DPReg8:$b, cc:$cond,
                                  jmptarget:$dst), "", []>;
def CMPBR8i : Pseudo<(outs), (ins DPReg8:$a, i8imm:$imm, cc:$cond,
                                  jmptarget:$dst), "", []>;
}
def : Pat<(FR6809cmpbr GR16:$a, GR16:$b, imm:$cond, bb:$dst),
          (CMPBR16  GR16:$a, GR16:$b, imm:$cond, bb:$dst)>;
def : Pat<(FR6809cmpbr GR16:$a, imm:$b, imm:$cond, bb:$dst),
          (CMPBR16i GR16:$a, imm:$b, imm:$cond, bb:$dst)>;
def : Pat<(FR6809cmpbr GR32:$a, GR32:$b, imm:$cond, bb:$dst),
          (CMPBR32  GR32:$a, GR32:$b, imm:$cond, bb:$dst)>;
def : Pat<(FR6809cmpbr GR32:$a, imm:$b, imm:$cond, bb:$dst),
          (CMPBR32i GR32:$a, imm:$b, imm:$cond, bb:$dst)>;
def : Pat<(FR6809cmpbr GR64:$a, GR64:$b, imm:$cond, bb:$dst),
          (CMPBR64  GR64:$a, GR64:$b, imm:$cond, bb:$dst)>;
def : Pat<(FR6809cmpbr GR64:$a, imm:$b, imm:$cond, bb:$dst),
          (CMPBR64i GR64:$a, imm:$b, imm:$cond, bb:$dst)>;
def : Pat<(FR6809cmpbr GR8:$a, GR8:$b, imm:$cond, bb:$dst),
          (CMPBR8   GR8:$a, GR8:$b, imm:$cond, bb:$dst)>;
def : Pat<(FR6809cmpbr GR8:$a, imm:$b, imm:$cond, bb:$dst),
          (CMPBR8i  GR8:$a, imm:$b, imm:$cond, bb:$dst)>;



//===---------------------------------------------------------------------===//
// Derefs with a constant offset, *(p + off), 0 < off <= 4080 (2026-12-19). The window is two consecutive pages, so
// after mapping p's block the byte at p + off is at window(p) + off: the 32-bit add (7 instructions) disappears.
// And the i32 load / store in place through the address port, like PTRLD16K.
//===---------------------------------------------------------------------===//
def offimm : Operand<i32> { let PrintMethod = "printStackOffset"; }      // a bare number, no '#'
def ptroff : ComplexPattern<i32, 2, "SelectPtrOff", [], [], 1>;
defvar WINK = "ldd\t$addr\n\tstd\t$$FF80\n\tldd\t$addr+2\n\tstd\t$$FF82\n\tldx\t$$FF84\n\t";
defvar WINH = "ldx\t$addr\n\tjsr\t__mmr_win\n\t";
multiclass PtrOff<string W, RegisterOperand A> {
def LD16 : Pseudo<(outs DPReg16:$dst), (ins A:$addr, offimm:$off), !strconcat(W, "ldd\t$off,x\n\tstd\t$dst"), []>;
def LD8  : Pseudo<(outs DPReg8:$dst),  (ins A:$addr, offimm:$off), !strconcat(W, "ldb\t$off,x\n\tstb\t$dst"), []>;
def LD8ZX: Pseudo<(outs DPReg16:$dst), (ins A:$addr, offimm:$off), !strconcat(W, "ldb\t$off,x\n\tclra\n\tstd\t$dst"), []>;
def LD8SX: Pseudo<(outs DPReg16:$dst), (ins A:$addr, offimm:$off), !strconcat(W, "ldb\t$off,x\n\tsex\n\tstd\t$dst"), []>;
def LD32 : Pseudo<(outs DPReg32:$dst), (ins A:$addr, offimm:$off),
                  !strconcat(W, "ldd\t$off,x\n\tstd\t$dst\n\tldd\t$off+2,x\n\tstd\t$dst+2"), []>;
def LD64 : Pseudo<(outs DPReg64:$dst), (ins A:$addr, offimm:$off),
                  !strconcat(W, "ldd\t$off,x\n\tstd\t$dst\n\tldd\t$off+2,x\n\tstd\t$dst+2\n\tldd\t$off+4,x\n\tstd\t$dst+4\n\tldd\t$off+6,x\n\tstd\t$dst+6"), []>;
def ST64 : Pseudo<(outs), (ins A:$addr, offimm:$off, DPReg64:$val),
                  !strconcat(W, "ldd\t$val\n\tstd\t$off,x\n\tldd\t$val+2\n\tstd\t$off+2,x\n\tldd\t$val+4\n\tstd\t$off+4,x\n\tldd\t$val+6\n\tstd\t$off+6,x"), []>;
def ST16 : Pseudo<(outs), (ins A:$addr, offimm:$off, DPReg16:$val), !strconcat(W, "ldd\t$val\n\tstd\t$off,x"), []>;
def ST8  : Pseudo<(outs), (ins A:$addr, offimm:$off, DPReg8:$val),  !strconcat(W, "ldb\t$val\n\tstb\t$off,x"), []>;
def ST32 : Pseudo<(outs), (ins A:$addr, offimm:$off, DPReg32:$val),
                  !strconcat(W, "ldd\t$val\n\tstd\t$off,x\n\tldd\t$val+2\n\tstd\t$off+2,x"), []>;
}
let Defs = [D, X, CC, WIN], isCodeGenOnly = 1 in {
defm PK : PtrOff<WINK, DPReg32>;
defm PH : PtrOff<WINH, PtrImm>;
}
// The same accesses through a window that is already open (made only by FR6809WindowReuse.cpp, after register
// allocation): PN = X holds the window address, PM = read it back from the port first.
multiclass PtrOpen<string W> {
def LD16 : Pseudo<(outs DPReg16:$dst), (ins offimm:$off), !strconcat(W, "ldd\t$off,x\n\tstd\t$dst"), []>;
def LD8  : Pseudo<(outs DPReg8:$dst),  (ins offimm:$off), !strconcat(W, "ldb\t$off,x\n\tstb\t$dst"), []>;
def LD8ZX: Pseudo<(outs DPReg16:$dst), (ins offimm:$off), !strconcat(W, "ldb\t$off,x\n\tclra\n\tstd\t$dst"), []>;
def LD8SX: Pseudo<(outs DPReg16:$dst), (ins offimm:$off), !strconcat(W, "ldb\t$off,x\n\tsex\n\tstd\t$dst"), []>;
def LD32 : Pseudo<(outs DPReg32:$dst), (ins offimm:$off),
                  !strconcat(W, "ldd\t$off,x\n\tstd\t$dst\n\tldd\t$off+2,x\n\tstd\t$dst+2"), []>;
def LD64 : Pseudo<(outs DPReg64:$dst), (ins offimm:$off),
                  !strconcat(W, "ldd\t$off,x\n\tstd\t$dst\n\tldd\t$off+2,x\n\tstd\t$dst+2\n\tldd\t$off+4,x\n\tstd\t$dst+4\n\tldd\t$off+6,x\n\tstd\t$dst+6"), []>;
def ST64 : Pseudo<(outs), (ins offimm:$off, DPReg64:$val),
                  !strconcat(W, "ldd\t$val\n\tstd\t$off,x\n\tldd\t$val+2\n\tstd\t$off+2,x\n\tldd\t$val+4\n\tstd\t$off+4,x\n\tldd\t$val+6\n\tstd\t$off+6,x"), []>;
def ST16 : Pseudo<(outs), (ins offimm:$off, DPReg16:$val), !strconcat(W, "ldd\t$val\n\tstd\t$off,x"), []>;
def ST8  : Pseudo<(outs), (ins offimm:$off, DPReg8:$val),  !strconcat(W, "ldb\t$val\n\tstb\t$off,x"), []>;
def ST32 : Pseudo<(outs), (ins offimm:$off, DPReg32:$val),
                  !strconcat(W, "ldd\t$val\n\tstd\t$off,x\n\tldd\t$val+2\n\tstd\t$off+2,x"), []>;
}
let isCodeGenOnly = 1, hasSideEffects = 1 in {
let Defs = [D, CC], Uses = [X, WIN] in defm PN : PtrOpen<"">;
let Defs = [D, X, CC], Uses = [WIN] in defm PM : PtrOpen<"ldx\t$$FF84\n\t">;
}
// doremi-kintex: a constant address in this CPU's own BRAM (physical $0FFF2000-$0FFF2FFF) is logical page 0, always
// mapped: no window at all (also made only by FR6809WindowReuse.cpp; $off = the logical address).
let isCodeGenOnly = 1, hasSideEffects = 1, Defs = [D, CC] in {
def NDLD16 : Pseudo<(outs DPReg16:$dst), (ins offimm:$off), "ldd\t$off\n\tstd\t$dst", []>;
def NDLD8  : Pseudo<(outs DPReg8:$dst),  (ins offimm:$off), "ldb\t$off\n\tstb\t$dst", []>;
def NDLD8ZX: Pseudo<(outs DPReg16:$dst), (ins offimm:$off), "ldb\t$off\n\tclra\n\tstd\t$dst", []>;
def NDLD8SX: Pseudo<(outs DPReg16:$dst), (ins offimm:$off), "ldb\t$off\n\tsex\n\tstd\t$dst", []>;
def NDLD32 : Pseudo<(outs DPReg32:$dst), (ins offimm:$off), "ldd\t$off\n\tstd\t$dst\n\tldd\t$off+2\n\tstd\t$dst+2", []>;
def NDLD64 : Pseudo<(outs DPReg64:$dst), (ins offimm:$off),
  "ldd\t$off\n\tstd\t$dst\n\tldd\t$off+2\n\tstd\t$dst+2\n\tldd\t$off+4\n\tstd\t$dst+4\n\tldd\t$off+6\n\tstd\t$dst+6", []>;
def NDST64 : Pseudo<(outs), (ins offimm:$off, DPReg64:$val),
  "ldd\t$val\n\tstd\t$off\n\tldd\t$val+2\n\tstd\t$off+2\n\tldd\t$val+4\n\tstd\t$off+4\n\tldd\t$val+6\n\tstd\t$off+6", []>;
def NDST16 : Pseudo<(outs), (ins offimm:$off, DPReg16:$val), "ldd\t$val\n\tstd\t$off", []>;
def NDST8  : Pseudo<(outs), (ins offimm:$off, DPReg8:$val),  "ldb\t$val\n\tstb\t$off", []>;
def NDST32 : Pseudo<(outs), (ins offimm:$off, DPReg32:$val), "ldd\t$val\n\tstd\t$off\n\tldd\t$val+2\n\tstd\t$off+2", []>;
}
multiclass PtrOffPat<string P> {
def : Pat<(i16 (load (ptroff GR32:$a, i32imm:$o))),       (!cast<Instruction>(P#"LD16") GR32:$a, i32imm:$o)>;
def : Pat<(i8  (load (ptroff GR32:$a, i32imm:$o))),       (!cast<Instruction>(P#"LD8") GR32:$a, i32imm:$o)>;
def : Pat<(i16 (zextloadi8 (ptroff GR32:$a, i32imm:$o))), (!cast<Instruction>(P#"LD8ZX") GR32:$a, i32imm:$o)>;
def : Pat<(i16 ( extloadi8 (ptroff GR32:$a, i32imm:$o))), (!cast<Instruction>(P#"LD8ZX") GR32:$a, i32imm:$o)>;
def : Pat<(i16 (sextloadi8 (ptroff GR32:$a, i32imm:$o))), (!cast<Instruction>(P#"LD8SX") GR32:$a, i32imm:$o)>;
def : Pat<(i32 (load (ptroff GR32:$a, i32imm:$o))),       (!cast<Instruction>(P#"LD32") GR32:$a, i32imm:$o)>;
def : Pat<(i64 (load (ptroff GR32:$a, i32imm:$o))),       (!cast<Instruction>(P#"LD64") GR32:$a, i32imm:$o)>;
def : Pat<(store GR64:$v, (ptroff GR32:$a, i32imm:$o)),   (!cast<Instruction>(P#"ST64") GR32:$a, i32imm:$o, GR64:$v)>;
def : Pat<(i32 (zextloadi8  (ptroff GR32:$a, i32imm:$o))), (ZEXTvm32 (!cast<Instruction>(P#"LD8ZX") GR32:$a, i32imm:$o))>;
def : Pat<(i32 ( extloadi8  (ptroff GR32:$a, i32imm:$o))), (ZEXTvm32 (!cast<Instruction>(P#"LD8ZX") GR32:$a, i32imm:$o))>;
def : Pat<(i32 (zextloadi16 (ptroff GR32:$a, i32imm:$o))), (ZEXTvm32 (!cast<Instruction>(P#"LD16") GR32:$a, i32imm:$o))>;
def : Pat<(i32 ( extloadi16 (ptroff GR32:$a, i32imm:$o))), (ZEXTvm32 (!cast<Instruction>(P#"LD16") GR32:$a, i32imm:$o))>;
def : Pat<(i32 (sextloadi16 (ptroff GR32:$a, i32imm:$o))), (SEXTvm32 (!cast<Instruction>(P#"LD16") GR32:$a, i32imm:$o))>;
def : Pat<(f16 (load (ptroff GR32:$a, i32imm:$o))),
          (COPY_TO_REGCLASS (!cast<Instruction>(P#"LD16") GR32:$a, i32imm:$o), FR16)>;
def : Pat<(store GR16:$v, (ptroff GR32:$a, i32imm:$o)),   (!cast<Instruction>(P#"ST16") GR32:$a, i32imm:$o, GR16:$v)>;
def : Pat<(store GR8:$v,  (ptroff GR32:$a, i32imm:$o)),   (!cast<Instruction>(P#"ST8") GR32:$a, i32imm:$o, GR8:$v)>;
def : Pat<(store GR32:$v, (ptroff GR32:$a, i32imm:$o)),   (!cast<Instruction>(P#"ST32") GR32:$a, i32imm:$o, GR32:$v)>;
def : Pat<(store FR16:$v, (ptroff GR32:$a, i32imm:$o)),
          (!cast<Instruction>(P#"ST16") GR32:$a, i32imm:$o, (COPY_TO_REGCLASS FR16:$v, GR16))>;
}
let Predicates = [HasInlineDeref], AddedComplexity = 30 in defm : PtrOffPat<"PK">;
let AddedComplexity = 20 in defm : PtrOffPat<"PH">;
let Predicates = [HasInlineDeref], AddedComplexity = 10 in {
def : Pat<(i32 (load GR32:$a)),       (PKLD32 GR32:$a, 0)>;
def : Pat<(store GR32:$v, GR32:$a),   (PKST32 GR32:$a, 0, GR32:$v)>;
def : Pat<(i64 (load GR32:$a)),       (PKLD64 GR32:$a, 0)>;
def : Pat<(store GR64:$v, GR32:$a),   (PKST64 GR32:$a, 0, GR64:$v)>;
}

//===---------------------------------------------------------------------===//
// i32 with an immediate, and the i32 compares (2026-12-19).
//===---------------------------------------------------------------------===//
def lo16x : SDNodeXForm<imm, [{ return CurDAG->getTargetConstant(N->getZExtValue() & 0xFFFF, SDLoc(N), MVT::i32); }]>;
def hi16x : SDNodeXForm<imm, [{ return CurDAG->getTargetConstant((N->getZExtValue() >> 16) & 0xFFFF, SDLoc(N), MVT::i32); }]>;
def b1x   : SDNodeXForm<imm, [{ return CurDAG->getTargetConstant((N->getZExtValue() >> 16) & 0xFF, SDLoc(N), MVT::i32); }]>;
def b0x   : SDNodeXForm<imm, [{ return CurDAG->getTargetConstant((N->getZExtValue() >> 24) & 0xFF, SDLoc(N), MVT::i32); }]>;
def imm32hi : PatLeaf<(imm), [{ return N->getValueType(0) == MVT::i32 && (N->getZExtValue() & 0xFFFF) == 0; }]>;  // low word 0
def imm32z  : PatLeaf<(imm), [{ return N->getValueType(0) == MVT::i32 && N->getZExtValue() == 0; }]>;
let Defs = [D, CC], isCodeGenOnly = 1 in {
def ADDvm32i  : Pseudo<(outs DPReg32:$rd), (ins DPReg32:$ra, i32imm:$lo, i32imm:$b1, i32imm:$b0),
   "ldd\t$ra+2\n\taddd\t$lo\n\tstd\t$rd+2\n\tldd\t$ra\n\tadcb\t$b1\n\tadca\t$b0\n\tstd\t$rd", []>;
// ADDvm32i with $rd = $ra, printed as one of these (FR6809AsmPrinter): the high word only moves on a carry
// (bcc 2 + inc <dp 2 + bne 2 + inc 2; bcc 2 + tst <dp 2 + bne 2 + dec 2 + dec 2). A pointer's step (2026-12-21).
def ADDvm32up : Pseudo<(outs DPReg32:$rd), (ins DPReg32:$ra, i32imm:$lo),
   "ldd\t$ra+2\n\taddd\t$lo\n\tstd\t$rd+2\n\tbcc\t*+8\n\tinc\t$rd+1\n\tbne\t*+4\n\tinc\t$rd", []>;
def ADDvm32dn : Pseudo<(outs DPReg32:$rd), (ins DPReg32:$ra, i32imm:$lo),
   "ldd\t$ra+2\n\tsubd\t$lo\n\tstd\t$rd+2\n\tbcc\t*+10\n\ttst\t$rd+1\n\tbne\t*+4\n\tdec\t$rd\n\tdec\t$rd+1", []>;
// 32 bits + a zero-extended 16.
def ADDvm32z  : Pseudo<(outs DPReg32:$rd), (ins DPReg32:$ra, DPReg16:$rb),
   "ldd\t$ra+2\n\taddd\t$rb\n\tstd\t$rd+2\n\tldd\t$ra\n\tadcb\t#0\n\tadca\t#0\n\tstd\t$rd", []>;
def ADDvm32zup : Pseudo<(outs DPReg32:$rd), (ins DPReg32:$ra, DPReg16:$rb),
   "ldd\t$ra+2\n\taddd\t$rb\n\tstd\t$rd+2\n\tbcc\t*+8\n\tinc\t$rd+1\n\tbne\t*+4\n\tinc\t$rd", []>;
def ADDvm32ih : Pseudo<(outs DPReg32:$rd), (ins DPReg32:$ra, i32imm:$hi),
   "ldd\t$ra\n\taddd\t$hi\n\tstd\t$rd\n\tldd\t$ra+2\n\tstd\t$rd+2", []>;
// C and N^V of a - b: the low words, then the high words with the borrow. (blt / bge read N^V of the last sbca,
// blo / bhs its C. Z is that of the top byte only: CMP32Z below is for == / !=.)
def CMPvm32   : Pseudo<(outs), (ins DPReg32:$a, DPReg32:$b),
   "ldd\t$a+2\n\tcmpd\t$b+2\n\tldd\t$a\n\tsbcb\t$b+1\n\tsbca\t$b", []>;
def CMPvm32i  : Pseudo<(outs), (ins DPReg32:$a, i32imm:$lo, i32imm:$b1, i32imm:$b0),
   "ldd\t$a+2\n\tcmpd\t$lo\n\tldd\t$a\n\tsbcb\t$b1\n\tsbca\t$b0", []>;
def CMPvm32ih : Pseudo<(outs), (ins DPReg32:$a, i32imm:$hi), "ldd\t$a\n\tcmpd\t$hi", []>;   // low word of the constant 0
// Z = all 32 bits equal. The short bne skips the second half with Z = 0 (bne 2 + ldd <dp 2 + cmpd <dp 3 / #imm 4 bytes).
def CMPZvm32  : Pseudo<(outs), (ins DPReg32:$a, DPReg32:$b),
   "ldd\t$a+2\n\tcmpd\t$b+2\n\tbne\t*+7\n\tldd\t$a\n\tcmpd\t$b", []>;
def CMPZvm32i : Pseudo<(outs), (ins DPReg32:$a, i32imm:$lo, i32imm:$hi),
   "ldd\t$a+2\n\tcmpd\t$lo\n\tbne\t*+8\n\tldd\t$a\n\tcmpd\t$hi", []>;
def CMPZvm32z : Pseudo<(outs), (ins DPReg32:$a), "ldd\t$a+2\n\tbne\t*+4\n\tldd\t$a", []>;
}
let AddedComplexity = 10 in
def : Pat<(add GR32:$a, (i32 (zext GR16:$b))), (ADDvm32z GR32:$a, GR16:$b)>;
let Predicates = [HasInlineDeref], AddedComplexity = 40 in {
def : Pat<(add GR32:$a, (i32 (zextloadi8  GR32:$p))), (ADDvm32z GR32:$a, (PTRLD8ZXK GR32:$p))>;
def : Pat<(add GR32:$a, (i32 (zextloadi16 GR32:$p))), (ADDvm32z GR32:$a, (PTRLD16K  GR32:$p))>;
}
def : Pat<(add GR32:$a, imm:$v),     (ADDvm32i GR32:$a, (lo16x $v), (b1x $v), (b0x $v))>;
let AddedComplexity = 5 in
def : Pat<(add GR32:$a, imm32hi:$v), (ADDvm32ih GR32:$a, (hi16x $v))>;
def : Pat<(FR6809cmp32  GR32:$a, GR32:$b), (CMPvm32  GR32:$a, GR32:$b)>;
def : Pat<(FR6809cmp32  GR32:$a, imm:$v),  (CMPvm32i GR32:$a, (lo16x $v), (b1x $v), (b0x $v))>;
def : Pat<(FR6809cmp32z GR32:$a, GR32:$b), (CMPZvm32  GR32:$a, GR32:$b)>;
def : Pat<(FR6809cmp32z GR32:$a, imm:$v),  (CMPZvm32i GR32:$a, (lo16x $v), (hi16x $v))>;
let AddedComplexity = 5 in {
def : Pat<(FR6809cmp32  GR32:$a, imm32hi:$v), (CMPvm32ih GR32:$a, (hi16x $v))>;
def : Pat<(FR6809cmp32z GR32:$a, imm32z),     (CMPZvm32z GR32:$a)>;
}

// Logic with an immediate, i8 / i16 / i32: split in expandPostRAPseudo, which skips the bytes the constant leaves alone.
let Defs = [B, CC], isCodeGenOnly = 1 in {
def ANDvm8i : Pseudo<(outs DPReg8:$rd), (ins DPReg8:$ra, i8imm:$imm), "ldb\t$ra\n\tandb\t$imm\n\tstb\t$rd", []>;
def ORvm8i  : Pseudo<(outs DPReg8:$rd), (ins DPReg8:$ra, i8imm:$imm), "ldb\t$ra\n\torb\t$imm\n\tstb\t$rd", []>;
def XORvm8i : Pseudo<(outs DPReg8:$rd), (ins DPReg8:$ra, i8imm:$imm), "ldb\t$ra\n\teorb\t$imm\n\tstb\t$rd", []>;
}
let Defs = [D, CC], Uses = [D], isCodeGenOnly = 1 in {
def ANDAimm : Pseudo<(outs), (ins i16imm:$imm), "anda\t$imm", []>;
def ANDBimm : Pseudo<(outs), (ins i16imm:$imm), "andb\t$imm", []>;
def ORAimm  : Pseudo<(outs), (ins i16imm:$imm), "ora\t$imm", []>;
def ORBimm  : Pseudo<(outs), (ins i16imm:$imm), "orb\t$imm", []>;
def EORAimm : Pseudo<(outs), (ins i16imm:$imm), "eora\t$imm", []>;
def EORBimm : Pseudo<(outs), (ins i16imm:$imm), "eorb\t$imm", []>;
}
let Defs = [D, CC], isCodeGenOnly = 1, isPseudo = 1 in {
def ANDvm16i : Pseudo<(outs DPReg16:$rd), (ins DPReg16:$ra, i16imm:$imm), "", []>;
def ORvm16i  : Pseudo<(outs DPReg16:$rd), (ins DPReg16:$ra, i16imm:$imm), "", []>;
def XORvm16i : Pseudo<(outs DPReg16:$rd), (ins DPReg16:$ra, i16imm:$imm), "", []>;
def ANDvm32i : Pseudo<(outs DPReg32:$rd), (ins DPReg32:$ra, i32imm:$imm), "", []>;
def ORvm32i  : Pseudo<(outs DPReg32:$rd), (ins DPReg32:$ra, i32imm:$imm), "", []>;
def XORvm32i : Pseudo<(outs DPReg32:$rd), (ins DPReg32:$ra, i32imm:$imm), "", []>;
}
def : Pat<(and GR8:$a,  imm:$v), (ANDvm8i  GR8:$a,  imm:$v)>;
def : Pat<(or  GR8:$a,  imm:$v), (ORvm8i   GR8:$a,  imm:$v)>;
def : Pat<(xor GR8:$a,  imm:$v), (XORvm8i  GR8:$a,  imm:$v)>;
def : Pat<(and GR16:$a, imm:$v), (ANDvm16i GR16:$a, imm:$v)>;
def : Pat<(or  GR16:$a, imm:$v), (ORvm16i  GR16:$a, imm:$v)>;
def : Pat<(xor GR16:$a, imm:$v), (XORvm16i GR16:$a, imm:$v)>;
def : Pat<(and GR32:$a, imm:$v), (ANDvm32i GR32:$a, imm:$v)>;
def : Pat<(or  GR32:$a, imm:$v), (ORvm32i  GR32:$a, imm:$v)>;
def : Pat<(xor GR32:$a, imm:$v), (XORvm32i GR32:$a, imm:$v)>;

// NOTE(Phase A): MSP430 flag/interrupt aliases (dint/eint/nop/clrc/setc...)
// removed -- they manipulated the MSP430 SR via 16-bit BIC/BIS and the CG
// register, neither of which maps to the 6809. Real 6809 ANDCC/ORCC/NOP
// will be added with the 6809 instruction rewrite.

// (MSP430 clr aliases removed with MOV8mc/MOV16mc; a zero store goes through
//  MOV8mi/MOV16mi like any other immediate.)

// (FR6809rla/rra/rrcl now select to the direct-page shift VM templates
//  SHL1vm/ASR1vm/LSR1vm -- see the shift section above.)



//===----------------------------------------------------------------------===//
// Non-Instruction Patterns

// extload (zero-extend a resident byte; don't-care high bits, so reuse ZEXrm16)
def : Pat<(extloadi16i8 addr:$src), (ZEXrm16 addr:$src)>;

// anyext
def : Pat<(i16 (anyext GR8:$src)),
          (SUBREG_TO_REG GR8:$src, sub_lo)>;

// truncs
def : Pat<(i8 (trunc GR16:$src)),
          (EXTRACT_SUBREG GR16:$src, sub_lo)>;
// Narrow an i32 to its low 16 bits = the low word (big-endian: sub_word_lo).
def : Pat<(i16 (trunc GR32:$src)),
          (EXTRACT_SUBREG GR32:$src, sub_word_lo)>;
// ... and on to i8 (low byte of the low word, via the composed subreg index).
def : Pat<(i8 (trunc GR32:$src)),
          (EXTRACT_SUBREG GR32:$src, sub_lobyte)>;
// Multi-level wide truncs (e.g. a shift amount truncated from i64/i128), each
// reaching the low word/byte/dword via a single composed subreg index.
def : Pat<(i16 (trunc GR64:$src)),  (EXTRACT_SUBREG GR64:$src,  sub_dword_loword)>;
def : Pat<(i8  (trunc GR64:$src)),  (EXTRACT_SUBREG GR64:$src,  sub_dword_lobyte)>;
def : Pat<(i32 (trunc GR128:$src)), (EXTRACT_SUBREG GR128:$src, sub_qword_lodword)>;
def : Pat<(i16 (trunc GR128:$src)), (EXTRACT_SUBREG GR128:$src, sub_qword_loword)>;
def : Pat<(i8  (trunc GR128:$src)), (EXTRACT_SUBREG GR128:$src, sub_qword_lobyte)>;

// GlobalAddress, ExternalSymbol
def : Pat<(i16 (FR6809Wrapper tglobaladdr:$dst)), (SETimm16 tglobaladdr:$dst)>;
def : Pat<(i16 (FR6809Wrapper texternalsym:$dst)), (SETimm16 texternalsym:$dst)>;
def : Pat<(i16 (FR6809Wrapper tblockaddress:$dst)), (SETimm16 tblockaddress:$dst)>;

def : Pat<(store (i16 (FR6809Wrapper tglobaladdr:$src)), addr:$dst),
          (MOV16mi addr:$dst, tglobaladdr:$src)>;
def : Pat<(store (i16 (FR6809Wrapper texternalsym:$src)), addr:$dst),
          (MOV16mi addr:$dst, texternalsym:$src)>;
def : Pat<(store (i16 (FR6809Wrapper tblockaddress:$src)), addr:$dst),
          (MOV16mi addr:$dst, tblockaddress:$src)>;

// (call patterns are defined with the JSR instructions: the callee is an
// i32 iPTR symbol now, not i16.)

// peephole: (x & 0xFF) is just the zero-extended low byte.
def : Pat<(and GR16:$src, 255), (ZEXrr16 (EXTRACT_SUBREG GR16:$src, sub_lo))>;

//===---------------------------------------------------------------------===//
// Whole-byte shifts (FR6809ISD::BSHL / BSRL / BSRA). Pseudos expanded after RA
// (FR6809InstrInfo::expandPostRAPseudo) into byte / word DP copies + fill.
// SGNfill: B = a DP byte -> D = its sign word ($0000 / $FFFF), used for the
// arithmetic-right fill.
//===---------------------------------------------------------------------===//
let Uses = [B], Defs = [D, CC], isCodeGenOnly = 1 in
def SGNfill : Pseudo<(outs), (ins), "sex\n\ttfr\ta,b", []>;
let Defs = [D, CC], isCodeGenOnly = 1, isPseudo = 1 in {
foreach W = [16, 32, 64, 128] in {
  defvar RC = !cast<RegisterClass>("GR"#W);
  def BSHL#W : Pseudo<(outs RC:$rd), (ins RC:$rs, i8imm:$k), "", []>;
  def BSRL#W : Pseudo<(outs RC:$rd), (ins RC:$rs, i8imm:$k), "", []>;
  def BSRA#W : Pseudo<(outs RC:$rd), (ins RC:$rs, i8imm:$k), "", []>;
}
}
foreach W = [16, 32, 64, 128] in {
  defvar RC = !cast<RegisterClass>("GR"#W);
  def : Pat<(FR6809bshl RC:$a, (i8 timm:$k)), (!cast<Instruction>("BSHL"#W) RC:$a, timm:$k)>;
  def : Pat<(FR6809bsrl RC:$a, (i8 timm:$k)), (!cast<Instruction>("BSRL"#W) RC:$a, timm:$k)>;
  def : Pat<(FR6809bsra RC:$a, (i8 timm:$k)), (!cast<Instruction>("BSRA"#W) RC:$a, timm:$k)>;
}

// A 16-bit word of a 64-bit value: (trunc (bsrl x, n)) with n = 2 / 4 / 6 bytes is just the word at DP
// byte 6 - n (big-endian), so copy that one word instead of shifting all 8 bytes and zero-filling
// (2026-12-18, sw/donut: taking the lanes of a <4 x i16> view of a half4 = an i64 bitcast). From a
// half4 it is the lane copy VEXT (no detour through a Q register).
let Defs = [D, CC], isCodeGenOnly = 1 in
foreach N = [2, 4, 6] in
def WEXT64_#N : Pseudo<(outs DPReg16:$rd), (ins DPReg64:$x),
                       !strconcat("ldd\t$x+", !cast<string>(!sub(6, N)), "\n\tstd\t$rd"), []>;
let Defs = [D, CC], isCodeGenOnly = 1 in
def WEXT32HI : Pseudo<(outs DPReg16:$rd), (ins DPReg32:$x), "ldd\t$x\n\tstd\t$rd", []>;
let AddedComplexity = 20 in {
foreach N = [2, 4, 6] in {
def : Pat<(i16 (trunc (FR6809bsrl GR64:$x, (i8 N)))), (!cast<Instruction>("WEXT64_"#N) GR64:$x)>;
def : Pat<(i16 (trunc (FR6809bsrl (i64 (bitconvert VR64:$v)), (i8 N)))),
          (COPY_TO_REGCLASS (!cast<Instruction>("VEXT"#!srl(!sub(6, N), 1)#"v4") VR64:$v), GR16)>;
}
def : Pat<(i16 (trunc (i64 (bitconvert VR64:$v)))), (COPY_TO_REGCLASS (VEXT3v4 VR64:$v), GR16)>;
// lane 2 comes as (trunc (bsrl (trunc-to-i32 x), 2)); and the same high word of any i32
def : Pat<(i16 (trunc (FR6809bsrl (i32 (trunc (i64 (bitconvert VR64:$v)))), (i8 2)))),
          (COPY_TO_REGCLASS (VEXT2v4 VR64:$v), GR16)>;
def : Pat<(i16 (trunc (FR6809bsrl GR32:$x, (i8 2)))), (WEXT32HI GR32:$x)>;
}

//===---------------------------------------------------------------------===//
// 2026-12-21 (Lua): i64 with an immediate and i64 orderings, bit fields, multiplies by a small constant.
//===---------------------------------------------------------------------===//
class QByte<int n> : SDNodeXForm<imm, "return CurDAG->getTargetConstant((N->getZExtValue() >> " # !sub(56, !mul(8, n)) #
                                      ") & 0xFF, SDLoc(N), MVT::i32);">;
foreach n = 0-5 in def qb#n : QByte<n>;
def qlo16 : SDNodeXForm<imm, [{ return CurDAG->getTargetConstant(N->getZExtValue() & 0xFFFF, SDLoc(N), MVT::i32); }]>;
let Defs = [D, CC], isCodeGenOnly = 1 in {
def CMPvm64  : Pseudo<(outs), (ins DPReg64:$a, DPReg64:$b),
   "ldd\t$a+6\n\tcmpd\t$b+6\n\tldd\t$a+4\n\tsbcb\t$b+5\n\tsbca\t$b+4\n\tldd\t$a+2\n\tsbcb\t$b+3\n\tsbca\t$b+2\n\t"
   "ldd\t$a\n\tsbcb\t$b+1\n\tsbca\t$b", []>;
def CMPvm64i : Pseudo<(outs), (ins DPReg64:$a, i32imm:$lo, i32imm:$b5, i32imm:$b4, i32imm:$b3, i32imm:$b2,
                                   i32imm:$b1, i32imm:$b0),
   "ldd\t$a+6\n\tcmpd\t$lo\n\tldd\t$a+4\n\tsbcb\t$b5\n\tsbca\t$b4\n\tldd\t$a+2\n\tsbcb\t$b3\n\tsbca\t$b2\n\t"
   "ldd\t$a\n\tsbcb\t$b1\n\tsbca\t$b0", []>;
}
def : Pat<(FR6809cmp64 GR64:$a, GR64:$b), (CMPvm64 GR64:$a, GR64:$b)>;
def : Pat<(FR6809cmp64 GR64:$a, imm:$v),
          (CMPvm64i GR64:$a, (qlo16 $v), (qb5 $v), (qb4 $v), (qb3 $v), (qb2 $v), (qb1 $v), (qb0 $v))>;
let Defs = [D, CC], Uses = [D, CC], isCodeGenOnly = 1 in {
def ADDDimm : Pseudo<(outs), (ins i16imm:$imm), "addd\t$imm", []>;
def ADCAimm : Pseudo<(outs), (ins i16imm:$imm), "adca\t$imm", []>;
def ADCBimm : Pseudo<(outs), (ins i16imm:$imm), "adcb\t$imm", []>;
}
// Split in expandPostRAPseudo like the narrower ones.
let Defs = [D, CC], isCodeGenOnly = 1, isPseudo = 1 in {
def ADDvm64i : Pseudo<(outs DPReg64:$rd), (ins DPReg64:$ra, i64imm:$imm), "", []>;
def ANDvm64i : Pseudo<(outs DPReg64:$rd), (ins DPReg64:$ra, i64imm:$imm), "", []>;
def ORvm64i  : Pseudo<(outs DPReg64:$rd), (ins DPReg64:$ra, i64imm:$imm), "", []>;
def XORvm64i : Pseudo<(outs DPReg64:$rd), (ins DPReg64:$ra, i64imm:$imm), "", []>;
}
def : Pat<(add GR64:$a, imm:$v), (ADDvm64i GR64:$a, imm:$v)>;
def : Pat<(and GR64:$a, imm:$v), (ANDvm64i GR64:$a, imm:$v)>;
def : Pat<(or  GR64:$a, imm:$v), (ORvm64i  GR64:$a, imm:$v)>;
def : Pat<(xor GR64:$a, imm:$v), (XORvm64i GR64:$a, imm:$v)>;

// $o is printed bare: "ldb <4+1". (An `andb #255` is dropped by the printer's peephole.)
foreach W = [16, 32, 64] in {
  defvar RO = !cast<RegisterOperand>("DPReg"#W);
  defvar RC = !cast<RegisterClass>("GR"#W);
  foreach K = 0-7 in {
  let Defs = [D, CC], isCodeGenOnly = 1 in
  def BFXB#W#_#K : Pseudo<(outs DPReg16:$rd), (ins RO:$rs, offimm:$o, i16imm:$m),
     !strconcat("ldb\t$rs+$o", !foldl("", !range(K), acc, i, !strconcat(acc, "\n\tlsrb")),
                "\n\tandb\t$m\n\tclra\n\tstd\t$rd"), []>;
  def : Pat<(FR6809bfxb RC:$a, timm:$o, (i8 K), timm:$m), (!cast<Instruction>("BFXB"#W#"_"#K) RC:$a, timm:$o, timm:$m)>;
  }
  foreach K = 1-7 in {
  let Defs = [D, CC], isCodeGenOnly = 1 in
  def BFXW#W#_#K : Pseudo<(outs DPReg16:$rd), (ins RO:$rs, offimm:$o, i16imm:$m),
     !strconcat("ldd\t$rs+$o",
                !if(!lt(K, 5), !foldl("", !range(K), acc, i, !strconcat(acc, "\n\tlsra\n\trorb")),
                    !strconcat(!foldl("", !range(!sub(8, K)), acc, i, !strconcat(acc, "\n\taslb\n\trola")), "\n\ttfr\ta,b")),
                "\n\tandb\t$m\n\tclra\n\tstd\t$rd"), []>;
  def : Pat<(FR6809bfxw RC:$a, timm:$o, (i8 K), timm:$m), (!cast<Instruction>("BFXW"#W#"_"#K) RC:$a, timm:$o, timm:$m)>;
  }
  let Defs = [D, CC], isCodeGenOnly = 1 in
  def WEX#W : Pseudo<(outs DPReg16:$rd), (ins RO:$rs, offimm:$o), "ldd\t$rs+$o\n\tstd\t$rd", []>;
  def : Pat<(FR6809wex RC:$a, timm:$o), (!cast<Instruction>("WEX"#W) RC:$a, timm:$o)>;
}

let Defs = [D, CC], isCodeGenOnly = 1 in {
def MULKB : Pseudo<(outs DPReg16:$rd), (ins DPReg16:$rs, i16imm:$c), "ldb\t$rs+1\n\tlda\t$c\n\tmul\n\tstd\t$rd", []>;
def MULBB : Pseudo<(outs DPReg16:$rd), (ins DPReg16:$ra, DPReg16:$rb), "lda\t$ra+1\n\tldb\t$rb+1\n\tmul\n\tstd\t$rd", []>;
let Constraints = "@earlyclobber $rd" in {
def MULKL16 : Pseudo<(outs DPReg16:$rd), (ins DPReg16:$rs, i16imm:$c),
   "ldb\t$rs+1\n\tlda\t$c\n\tmul\n\tstd\t$rd\n\tldb\t$rs\n\tlda\t$c\n\tmul\n\taddb\t$rd\n\tstb\t$rd", []>;
def MULKU : Pseudo<(outs DPReg32:$rd), (ins DPReg16:$rs, i16imm:$c),
   "ldb\t$rs+1\n\tlda\t$c\n\tmul\n\tstd\t$rd+2\n\tldb\t$rs\n\tlda\t$c\n\tmul\n\taddb\t$rd+2\n\tadca\t#0\n\tstd\t$rd+1\n\t"
   "ldb\t#0\n\tstb\t$rd", []>;
def MULKL32 : Pseudo<(outs DPReg32:$rd), (ins DPReg32:$rs, i16imm:$c),
   "ldb\t$rs+3\n\tlda\t$c\n\tmul\n\tstd\t$rd+2\n\tldb\t$rs+1\n\tlda\t$c\n\tmul\n\tstd\t$rd\n\t"
   "ldb\t$rs+2\n\tlda\t$c\n\tmul\n\taddd\t$rd+1\n\tstd\t$rd+1\n\tbcc\t*+4\n\tinc\t$rd\n\t"
   "ldb\t$rs\n\tlda\t$c\n\tmul\n\taddb\t$rd\n\tstb\t$rd", []>;
}
}
def : Pat<(FR6809mulkb GR16:$a, (i16 timm:$c)), (MULKB GR16:$a, timm:$c)>;
def : Pat<(FR6809mulbb GR16:$a, GR16:$b),       (MULBB GR16:$a, GR16:$b)>;
def : Pat<(FR6809mulku GR16:$a, (i16 timm:$c)), (MULKU GR16:$a, timm:$c)>;
def : Pat<(i16 (FR6809mulkl GR16:$a, (i16 timm:$c))), (MULKL16 GR16:$a, timm:$c)>;
def : Pat<(i32 (FR6809mulkl GR32:$a, (i16 timm:$c))), (MULKL32 GR32:$a, timm:$c)>;
