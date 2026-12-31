//===-- FR6809ISelLowering.cpp - FR6809 DAG Lowering Implementation  ------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This file implements the FR6809TargetLowering class.
//
//===----------------------------------------------------------------------===//

#include "FR6809ISelLowering.h"
#include "FR6809.h"
#include "FR6809MachineFunctionInfo.h"
#include "FR6809SelectionDAGInfo.h"
#include "FR6809Subtarget.h"
#include "FR6809TargetMachine.h"
#include "llvm/CodeGen/CallingConvLower.h"
#include "llvm/CodeGen/MachineFrameInfo.h"
#include "llvm/CodeGen/MachineFunction.h"
#include "llvm/CodeGen/MachineInstrBuilder.h"
#include "llvm/CodeGen/MachineRegisterInfo.h"
#include "llvm/CodeGen/TargetLoweringObjectFileImpl.h"
#include "llvm/CodeGen/ValueTypes.h"
#include "llvm/IR/CallingConv.h"
#include "llvm/IR/DerivedTypes.h"
#include "llvm/IR/Function.h"
#include "llvm/IR/Intrinsics.h"
#include "llvm/Support/CommandLine.h"
#include "llvm/Support/Debug.h"
#include "llvm/Support/KnownBits.h"
#include "llvm/Support/ErrorHandling.h"
#include "llvm/Support/raw_ostream.h"
using namespace llvm;

#define DEBUG_TYPE "fr6809-lower"

static cl::opt<bool>FR6809NoLegalImmediate(
  "fr6809-no-legal-immediate", cl::Hidden,
  cl::desc("Enable non legal immediates (for testing purposes only)"),
  cl::init(false));

FR6809TargetLowering::FR6809TargetLowering(const TargetMachine &TM,
                                           const FR6809Subtarget &STI)
    : TargetLowering(TM, STI) {

  // Set up the register classes.
  addRegisterClass(MVT::i8,  &FR6809::GR8RegClass);
  addRegisterClass(MVT::i16, &FR6809::GR16RegClass);
  // i32 is the pointer type (datalayout p:32:8); its register class carries
  // 32-bit flat physical addresses. Making it legal stops the type legalizer
  // from expanding pointers into i16 halves it doesn't know how to recombine.
  addRegisterClass(MVT::i32, &FR6809::GR32RegClass);
  // i64 (`long long` / Rust i64,u64) is legal too -- a GR64 (Q) carrier = pair
  // of GR32. Making it legal (rather than expanding to i32 halves) keeps it
  // consistent with the i32 model; add/sub/logical/ext are wide DP templates,
  // mul/div/rem and shifts are libcalls.
  addRegisterClass(MVT::i64, &FR6809::GR64RegClass);
  // i128 is legal too (GR128 = pair of GR64), same pattern as i64. core uses
  // u128/i128 (fmt, wide math); making it legal keeps it consistent with the
  // i32/i64 model rather than expanding to i64 pairs the legalizer would then
  // need carry chains to recombine.
  addRegisterClass(MVT::i128, &FR6809::GR128RegClass);
  // half (IEEE binary16) is a first-class value here: doremi has a hardware
  // FP16 FPU ($FF80-$FF87 MMIO). A half is 16 bits, so it rides the same GR16
  // imaginary registers as i16; arithmetic is custom-lowered to calls that
  // drive the FPU. Making f16 legal stops LLVM from soft-promoting it to f32
  // (we have no f32 -- the FPU is the float unit).
  // With +softfp16 it stays illegal, and LLVM does exactly that.
  if (STI.hasFP16())
    addRegisterClass(MVT::f16, &FR6809::FR16RegClass);
  // v4f16 (doremi-kintex fp16 SIMD, FeatureSIMD16) rides the 64-bit carriers
  // Q0..Q7. Without the feature it stays illegal and is scalarised to f16.
  if (STI.hasSIMD16())
    addRegisterClass(MVT::v4f16, &FR6809::VR64RegClass);

  // Compute derived properties from the register classes
  computeRegisterProperties(STI.getRegisterInfo());

  // Provide all sorts of operation actions
  setStackPointerRegisterToSaveRestore(FR6809::S);
  setBooleanContents(ZeroOrOneBooleanContent);
  setBooleanVectorContents(ZeroOrOneBooleanContent); // FIXME: Is this correct?

  for (MVT VT : MVT::integer_valuetypes()) {
    setLoadExtAction(ISD::EXTLOAD,  VT, MVT::i1,  Promote);
    setLoadExtAction(ISD::SEXTLOAD, VT, MVT::i1,  Promote);
    setLoadExtAction(ISD::ZEXTLOAD, VT, MVT::i1,  Promote);
    setLoadExtAction(ISD::SEXTLOAD, VT, MVT::i8,  Expand);
    setLoadExtAction(ISD::SEXTLOAD, VT, MVT::i16, Expand);
  }

  // No wide extending loads: expand an extload/zextload/sextload that targets a
  // legal wide integer (i64/i128) into a plain narrow load followed by a
  // separate extend (PTRLD32 + ZEXTvm64, etc.). The i32 ext-load patterns
  // (byte/word helper results widened to the pointer carrier) are left intact.
  for (MVT VT : {MVT::i64, MVT::i128})
    for (MVT MemVT : {MVT::i8, MVT::i16, MVT::i32, MVT::i64})
      if (VT.bitsGT(MemVT)) {
        setLoadExtAction(ISD::EXTLOAD,  VT, MemVT, Expand);
        setLoadExtAction(ISD::ZEXTLOAD, VT, MemVT, Expand);
        setLoadExtAction(ISD::SEXTLOAD, VT, MemVT, Expand);
      }

  // short -> int in one go (the expansion was zero-extend, then sign-extend in place)
  setLoadExtAction(ISD::SEXTLOAD, MVT::i32, MVT::i16, Legal);

  // We have no truncating stores: expand every truncstore (from any legal wide
  // integer to a narrower one) into a value truncate followed by a plain store
  // of the narrow value. i32/i64/i128 are legal here, so their truncstores must
  // be expanded too, not just i16->i8.
  for (MVT VT : MVT::integer_valuetypes())
    for (MVT MemVT : MVT::integer_valuetypes())
      if (VT.bitsGT(MemVT))
        setTruncStoreAction(VT, MemVT, Expand);

  setOperationAction(ISD::SRA,              MVT::i8,    Custom);
  setOperationAction(ISD::SHL,              MVT::i8,    Custom);
  setOperationAction(ISD::SRL,              MVT::i8,    Custom);
  setOperationAction(ISD::SRA,              MVT::i16,   Custom);
  setOperationAction(ISD::SHL,              MVT::i16,   Custom);
  setOperationAction(ISD::SRL,              MVT::i16,   Custom);
  // i32 shifts: a constant count chains the single-step wide templates
  // (LowerShifts); a variable count goes to the loop inserter (EmitShiftInstr).
  setOperationAction(ISD::SRA,              MVT::i32,   Custom);
  setOperationAction(ISD::SHL,              MVT::i32,   Custom);
  setOperationAction(ISD::SRL,              MVT::i32,   Custom);
  setOperationAction(ISD::ROTL,             MVT::i8,    Expand);
  setOperationAction(ISD::ROTR,             MVT::i8,    Expand);
  setOperationAction(ISD::ROTL,             MVT::i16,   Expand);
  setOperationAction(ISD::ROTR,             MVT::i16,   Expand);
  // i32 is legal (pointer carrier) -> rotates default to Legal with no pattern.
  setOperationAction(ISD::ROTL,             MVT::i32,   Expand);
  setOperationAction(ISD::ROTR,             MVT::i32,   Expand);
  // Other ops that default to Legal on our legal wide types (i32/i64/i128) but
  // have no pattern -- expand them to the basic ops we do implement. (Rust core
  // uses min/max/abs widely.) Crash-driven additions live here too.
  for (MVT VT : {MVT::i32, MVT::i64, MVT::i128}) {
    setOperationAction(ISD::SMIN, VT, Expand);
    setOperationAction(ISD::SMAX, VT, Expand);
    setOperationAction(ISD::UMIN, VT, Expand);
    setOperationAction(ISD::UMAX, VT, Expand);
    setOperationAction(ISD::ABS,  VT, Expand);
  }
  // Pointers are i32 (flat physical addresses), so symbol references are i32.
  setOperationAction(ISD::GlobalAddress,    MVT::i32,   Custom);
  setOperationAction(ISD::ExternalSymbol,   MVT::i32,   Custom);
  setOperationAction(ISD::BlockAddress,     MVT::i32,   Custom);
  setOperationAction(ISD::BR_JT,            MVT::Other, Custom);
  setOperationAction(ISD::BRIND,            MVT::Other, Custom);
  setOperationAction(ISD::BR_CC,            MVT::i8,    Custom);
  setOperationAction(ISD::BR_CC,            MVT::i16,   Custom);
  setOperationAction(ISD::BRCOND,           MVT::Other, Expand);
  setOperationAction(ISD::SETCC,            MVT::i8,    Custom);
  setOperationAction(ISD::SETCC,            MVT::i16,   Custom);
  setOperationAction(ISD::SELECT,           MVT::i8,    Expand);
  setOperationAction(ISD::SELECT,           MVT::i16,   Expand);
  setOperationAction(ISD::SELECT_CC,        MVT::i8,    Custom);
  setOperationAction(ISD::SELECT_CC,        MVT::i16,   Custom);
  // i32 comparisons: CMP32 / CMP32Z / CMPBR32; an i32-valued select uses the Select32 inserter.
  setOperationAction(ISD::SETCC,            MVT::i32,   Custom);
  setOperationAction(ISD::BR_CC,            MVT::i32,   Custom);
  setOperationAction(ISD::SELECT,           MVT::i32,   Expand);
  setOperationAction(ISD::SELECT_CC,        MVT::i32,   Custom);
  setOperationAction(ISD::SIGN_EXTEND,      MVT::i16,   Custom);
  setOperationAction(ISD::DYNAMIC_STACKALLOC, MVT::i32, Custom);
  setOperationAction(ISD::STACKSAVE,        MVT::Other, Custom);
  setOperationAction(ISD::STACKRESTORE,     MVT::Other, Custom);

  setOperationAction(ISD::CTTZ,             MVT::i8,    Expand);
  setOperationAction(ISD::CTTZ,             MVT::i16,   Expand);
  setOperationAction(ISD::CTLZ,             MVT::i8,    Expand);
  setOperationAction(ISD::CTLZ,             MVT::i16,   Expand);
  setOperationAction(ISD::CTPOP,            MVT::i8,    Expand);
  setOperationAction(ISD::CTPOP,            MVT::i16,   Expand);
  // CTLZ/CTPOP on a wide integer: Custom -> a single libgcc call (LowerCountOp).
  // The generic Expand bit-twiddle multiplied by our one-template-per-bit
  // constant shifts blew up to minutes per function (NonZero::<i128>). CTTZ has
  // no libgcc entry, so leave it Expand -- it lowers via CTPOP (now a libcall)
  // and core only uses cttz on i32 anyway. (The i64/i128 sections below no
  // longer set these; they are all handled here.)
  for (MVT VT : {MVT::i32, MVT::i64, MVT::i128}) {
    setOperationAction(ISD::CTLZ,             VT, Custom);
    setOperationAction(ISD::CTLZ_ZERO_POISON, VT, Custom);
    setOperationAction(ISD::CTPOP,            VT, Custom);
    setOperationAction(ISD::CTTZ,             VT, Expand);
    setOperationAction(ISD::CTTZ_ZERO_POISON, VT, Expand);
  }

  // i32 is legal (pointer carrier); bswap defaults to Legal with no pattern.
  // Expand it (byte swap via shifts/and/or) like i64/i128. i16 has a template.
  setOperationAction(ISD::BSWAP,            MVT::i32,   Expand);

  setOperationAction(ISD::SHL_PARTS,        MVT::i8,    Expand);
  setOperationAction(ISD::SHL_PARTS,        MVT::i16,   Expand);
  setOperationAction(ISD::SRL_PARTS,        MVT::i8,    Expand);
  setOperationAction(ISD::SRL_PARTS,        MVT::i16,   Expand);
  setOperationAction(ISD::SRA_PARTS,        MVT::i8,    Expand);
  setOperationAction(ISD::SRA_PARTS,        MVT::i16,   Expand);

  setOperationAction(ISD::SIGN_EXTEND_INREG, MVT::i1,   Expand);
  // i32/i64/i128 sign_extend_inreg are matched by ISel patterns (dedicated DP
  // templates composed up the rungs); the DAG combiner can create these nodes
  // after operation legalization, so a pattern (not Expand) is what catches them.

  // FIXME: Implement efficiently multiplication by a constant
  setOperationAction(ISD::MUL,              MVT::i8,    Promote);
  setOperationAction(ISD::MULHS,            MVT::i8,    Promote);
  setOperationAction(ISD::MULHU,            MVT::i8,    Promote);
  setOperationAction(ISD::SMUL_LOHI,        MVT::i8,    Promote);
  setOperationAction(ISD::UMUL_LOHI,        MVT::i8,    Promote);
  setOperationAction(ISD::MUL,              MVT::i16,   Custom);        // LowerMUL, else __mulhi3
  setOperationAction(ISD::MULHS,            MVT::i16,   Expand);
  setOperationAction(ISD::MULHU,            MVT::i16,   Expand);
  setOperationAction(ISD::SMUL_LOHI,        MVT::i16,   Expand);
  setOperationAction(ISD::UMUL_LOHI,        MVT::i16,   Expand);
  // i32 is a legal type here (it carries pointers), so its arithmetic defaults
  // to Legal -- force the wide ops we have no instruction for to libcalls
  // (__mulsi3 etc., hand-written in fr6809_rt.s).
  setOperationAction(ISD::MUL,              MVT::i32,   Custom);        // LowerMUL, else __mulsi3
  // bits of a shifted value: LowerBitField
  for (MVT VT : {MVT::i16, MVT::i32, MVT::i64})
    setOperationAction(ISD::AND, VT, Custom);
  for (MVT VT : {MVT::i8, MVT::i16, MVT::i32})
    setOperationAction(ISD::TRUNCATE, VT, Custom);
  setOperationAction(ISD::MULHS,            MVT::i32,   Expand);
  setOperationAction(ISD::MULHU,            MVT::i32,   Expand);
  setOperationAction(ISD::SMUL_LOHI,        MVT::i32,   Expand);
  setOperationAction(ISD::UMUL_LOHI,        MVT::i32,   Expand);

  setOperationAction(ISD::UDIV,             MVT::i8,    Promote);
  setOperationAction(ISD::UDIVREM,          MVT::i8,    Promote);
  setOperationAction(ISD::UREM,             MVT::i8,    Promote);
  setOperationAction(ISD::SDIV,             MVT::i8,    Promote);
  setOperationAction(ISD::SDIVREM,          MVT::i8,    Promote);
  setOperationAction(ISD::SREM,             MVT::i8,    Promote);
  setOperationAction(ISD::UDIV,             MVT::i16,   LibCall);
  setOperationAction(ISD::UDIVREM,          MVT::i16,   Expand);
  setOperationAction(ISD::UREM,             MVT::i16,   LibCall);
  setOperationAction(ISD::SDIV,             MVT::i16,   LibCall);
  setOperationAction(ISD::SDIVREM,          MVT::i16,   Expand);
  setOperationAction(ISD::SREM,             MVT::i16,   LibCall);
  setOperationAction(ISD::UDIV,             MVT::i32,   LibCall);
  setOperationAction(ISD::UDIVREM,          MVT::i32,   Expand);
  setOperationAction(ISD::UREM,             MVT::i32,   LibCall);
  setOperationAction(ISD::SDIV,             MVT::i32,   LibCall);
  setOperationAction(ISD::SDIVREM,          MVT::i32,   Expand);
  setOperationAction(ISD::SREM,             MVT::i32,   LibCall);

  // i64 (long): add/sub/and/or/xor and ext/trunc are wide DP-template patterns
  // (Legal). Everything heavier is a compiler-rt libcall, and the lo/hi and
  // rotate/bit-count nodes are expanded onto those.
  setOperationAction(ISD::MUL,              MVT::i64,   LibCall);
  setOperationAction(ISD::MULHS,            MVT::i64,   Expand);
  setOperationAction(ISD::MULHU,            MVT::i64,   Expand);
  setOperationAction(ISD::SMUL_LOHI,        MVT::i64,   Expand);
  setOperationAction(ISD::UMUL_LOHI,        MVT::i64,   Expand);
  setOperationAction(ISD::UDIV,             MVT::i64,   LibCall);
  setOperationAction(ISD::SDIV,             MVT::i64,   LibCall);
  setOperationAction(ISD::UREM,             MVT::i64,   LibCall);
  setOperationAction(ISD::SREM,             MVT::i64,   LibCall);
  setOperationAction(ISD::UDIVREM,          MVT::i64,   Expand);
  setOperationAction(ISD::SDIVREM,          MVT::i64,   Expand);
  // Shifts are Custom like i32 (LowerShifts): a constant count becomes a chain
  // of single-step DP templates, a variable count goes to the loop inserter.
  // (LibCall does nothing for a *legal* wide type -- the operation legalizer
  // only emits __ashldi3/etc. when type-splitting an illegal integer, which
  // never happens here since i64 has its own register class.)
  setOperationAction(ISD::SHL,              MVT::i64,   Custom);
  setOperationAction(ISD::SRL,              MVT::i64,   Custom);
  setOperationAction(ISD::SRA,              MVT::i64,   Custom);
  setOperationAction(ISD::SHL_PARTS,        MVT::i64,   Expand);
  setOperationAction(ISD::SRL_PARTS,        MVT::i64,   Expand);
  setOperationAction(ISD::SRA_PARTS,        MVT::i64,   Expand);
  setOperationAction(ISD::ROTL,             MVT::i64,   Expand);
  setOperationAction(ISD::ROTR,             MVT::i64,   Expand);
  // CTTZ/CTLZ/CTPOP i64 are set in the consolidated count-op loop above.
  setOperationAction(ISD::BSWAP,            MVT::i64,   Expand);
  // i64 comparisons / select: the compare operands decompose into hi/lo i32
  // tests (combineI64SetCC); an i64-valued select uses the Select64 inserter.
  setOperationAction(ISD::SETCC,            MVT::i64,   Custom);
  setOperationAction(ISD::BR_CC,            MVT::i64,   Custom);
  setOperationAction(ISD::SELECT,           MVT::i64,   Expand);
  setOperationAction(ISD::SELECT_CC,        MVT::i64,   Custom);

  // i128: same treatment as i64 (add/sub/logical/ext/trunc are wide DP
  // templates; mul/div/rem/shift are libcalls; compares decompose into hi/lo
  // i64 tests).
  setOperationAction(ISD::MUL,              MVT::i128,  LibCall);
  setOperationAction(ISD::MULHS,            MVT::i128,  Expand);
  setOperationAction(ISD::MULHU,            MVT::i128,  Expand);
  setOperationAction(ISD::SMUL_LOHI,        MVT::i128,  Expand);
  setOperationAction(ISD::UMUL_LOHI,        MVT::i128,  Expand);
  setOperationAction(ISD::UDIV,             MVT::i128,  LibCall);
  setOperationAction(ISD::SDIV,             MVT::i128,  LibCall);
  setOperationAction(ISD::UREM,             MVT::i128,  LibCall);
  setOperationAction(ISD::SREM,             MVT::i128,  LibCall);
  // Combined div+rem on i128: Expand inline-expands a 128-bit long division
  // (minutes of compile time -- core's u128 radix formatting does div+rem by the
  // base in a loop). There is no __udivmodti4 in LLVM's runtime-libcall table,
  // so Custom-lower it (LowerDIVREM) to a divide plus rem = a - (a/b)*b, reusing
  // the __udivti3 / __multi3 libcalls. (Custom also keeps the DAG combiner from
  // re-splitting it into a UREM, which would loop.)
  setOperationAction(ISD::UDIVREM,          MVT::i128,  Custom);
  setOperationAction(ISD::SDIVREM,          MVT::i128,  Custom);
  // See the i64 note above: Custom (LowerShifts), not LibCall.
  setOperationAction(ISD::SHL,              MVT::i128,  Custom);
  setOperationAction(ISD::SRL,              MVT::i128,  Custom);
  setOperationAction(ISD::SRA,              MVT::i128,  Custom);
  setOperationAction(ISD::SHL_PARTS,        MVT::i128,  Expand);
  setOperationAction(ISD::SRL_PARTS,        MVT::i128,  Expand);
  setOperationAction(ISD::SRA_PARTS,        MVT::i128,  Expand);
  setOperationAction(ISD::ROTL,             MVT::i128,  Expand);
  setOperationAction(ISD::ROTR,             MVT::i128,  Expand);
  // CTTZ/CTLZ/CTPOP i128 are set in the consolidated count-op loop above.
  setOperationAction(ISD::BSWAP,            MVT::i128,  Expand);
  // Overflow-checked i128 multiply: the generic expansion widens to i256, which
  // is illegal, so it falls back to forceExpandWideMUL -- tens of minutes of
  // compile time per function (core's i128 checked_mul). Custom-lower it
  // (LowerXMULO): UMULO via an i64-half schoolbook (each sub-op stays bounded),
  // SMULO via the __muloti4 libcall. (i32/i64 MULO widen to a legal type and are
  // already cheap, so they stay on the default path.)
  setOperationAction(ISD::UMULO,            MVT::i128,  Custom);
  setOperationAction(ISD::SMULO,            MVT::i128,  Custom);
  setOperationAction(ISD::SETCC,            MVT::i128,  Custom);
  setOperationAction(ISD::BR_CC,            MVT::i128,  Custom);
  setOperationAction(ISD::SELECT,           MVT::i128,  Expand);
  setOperationAction(ISD::SELECT_CC,        MVT::i128,  Custom);
  // An i128 literal is materialised as a BUILD_PAIR of two i64 constants
  // (a single MachineOperand immediate can't hold 128 bits).
  setOperationAction(ISD::Constant,         MVT::i128,  Custom);

  // half (f16) arithmetic -> the hardware FP16 FPU, reached through MMIO helper
  // calls (fr6809_rt.s __fp16_*). Custom (not LibCall) because LLVM has no
  // native f16 arith libcalls -- its default would soft-promote f16 to f32,
  // which we must avoid (the FPU *is* the float unit; there is no f32). A half
  // constant is materialised as its 16-bit pattern (bitcast from i16).
  if (STI.hasFP16()) {
    setOperationAction(ISD::FADD,             MVT::f16,   Custom);
    setOperationAction(ISD::FSUB,             MVT::f16,   Custom);
    setOperationAction(ISD::FMUL,             MVT::f16,   Custom);
    setOperationAction(ISD::FDIV,             MVT::f16,   Custom);
    setOperationAction(ISD::FSQRT,            MVT::f16,   Custom);
    // No FPU sign ops; expand to the integer sign-bit trick (xor/and on the i16
    // bit pattern). The FPU only does the arithmetic ops set Custom above.
    setOperationAction(ISD::FNEG,             MVT::f16,   Expand);
    setOperationAction(ISD::FABS,             MVT::f16,   Expand);
    setOperationAction(ISD::FCOPYSIGN,        MVT::f16,   Expand);
    // half <-> signed i16 conversions use the FPU's I2H / H2I ops. The legalizer
    // keys SINT_TO_FP on the integer operand type and FP_TO_SINT on the integer
    // result type, so set both relevant value types Custom.
    // (2026-12-19: every int type up to i32, signed and unsigned; see
    // LowerIntToFP16 / LowerFP16ToInt. InstCombine also turns a sitofp of a
    // known-non-negative value into `uitofp nneg`.)
    for (MVT VT : {MVT::i8, MVT::i16, MVT::i32, MVT::f16})
      for (unsigned Opc : {ISD::SINT_TO_FP, ISD::UINT_TO_FP, ISD::FP_TO_SINT,
                           ISD::FP_TO_UINT})
        setOperationAction(Opc, VT, Custom);
    // half compares use the FPU's CMP op; branches/selects on half decompose to
    // a SETCC (the FPU compare) feeding an integer branch/select.
    setOperationAction(ISD::SETCC,            MVT::f16,   Custom);
    setOperationAction(ISD::BR_CC,            MVT::f16,   Expand);
    setOperationAction(ISD::SELECT_CC,        MVT::f16,   Expand);
    // A half select is an i16 select on the bit patterns (bitcast is free).
    setOperationAction(ISD::SELECT,           MVT::f16,   Custom);
  }
  // Don't let the legalizer try to widen half to f32 for these.
  setOperationAction(ISD::FP_EXTEND,        MVT::f32,   Expand);
  setOperationAction(ISD::FP_ROUND,         MVT::f16,   Expand);

  // v4f16 on the doremi-kintex fp16 SIMD unit. Everything starts Expand (the
  // legalizer unrolls it to f16 lanes); then the ops the unit does in one go
  // are Legal (FR6809InstrInfo.td: the V* templates). Loads/stores/bitcasts
  // reuse the i64 carrier moves; lanes are the carrier's 16-bit sub-registers,
  // so build_vector and constant-index extract/insert are register-level.
  if (STI.hasSIMD16()) {
    for (unsigned Opc = 0; Opc < ISD::BUILTIN_OP_END; ++Opc)
      setOperationAction(Opc, MVT::v4f16, Expand);
    for (unsigned Opc : {ISD::LOAD, ISD::STORE, ISD::BITCAST, ISD::UNDEF,
                         ISD::FREEZE, ISD::BUILD_VECTOR,
                         ISD::FADD, ISD::FSUB, ISD::FMUL, ISD::FDIV,
                         ISD::FSQRT, ISD::FNEG, ISD::FABS,
                         ISD::FMINNUM, ISD::FMAXNUM})
      setOperationAction(Opc, MVT::v4f16, Legal);
    // A constant lane index is a sub-register; a variable one goes through
    // memory (LowerOperation returns no node -> the legalizer expands).
    setOperationAction(ISD::EXTRACT_VECTOR_ELT, MVT::v4f16, Custom);
    setOperationAction(ISD::INSERT_VECTOR_ELT,  MVT::v4f16, Custom);
    // (vselect (setcc a, b, cc), x, y) -> FR6809ISD::VSELCC (PerformDAGCombine)
    setTargetDAGCombine(ISD::VSELECT);
    // splat(1.0) / sqrt(x) -> FR6809ISD::VRSQ (the unit's RSQ op)
    setTargetDAGCombine(ISD::FDIV);
  }

  // varargs support
  setOperationAction(ISD::VASTART,          MVT::Other, Custom);
  setOperationAction(ISD::VAARG,            MVT::Other, Expand);
  setOperationAction(ISD::VAEND,            MVT::Other, Expand);
  setOperationAction(ISD::VACOPY,           MVT::Other, Expand);
  setOperationAction(ISD::JumpTable,        MVT::i32,   Custom);

  setMinFunctionAlignment(Align(2));
  setPrefFunctionAlignment(Align(2));
  // Single core: support atomics up to our widest integer, but expand every
  // atomic op to its plain (non-atomic) equivalent in IR (the shouldExpand*
  // hooks below). A fence is then a no-op.
  setMaxAtomicSizeInBitsSupported(128);
  setOperationAction(ISD::ATOMIC_FENCE, MVT::Other, Expand);
}

// On a single core there is no concurrency, so every atomic memory operation is
// equivalent to its plain counterpart. AtomicExpandPass rewrites loads/stores/
// RMW/cmpxchg to non-atomic form before instruction selection, so no atomic
// SDNode ever reaches the SelectionDAG (which has no atomic instructions to
// match).
TargetLoweringBase::AtomicExpansionKind
FR6809TargetLowering::shouldExpandAtomicLoadInIR(LoadInst *) const {
  return AtomicExpansionKind::NotAtomic;
}
TargetLoweringBase::AtomicExpansionKind
FR6809TargetLowering::shouldExpandAtomicStoreInIR(StoreInst *) const {
  return AtomicExpansionKind::NotAtomic;
}
TargetLoweringBase::AtomicExpansionKind
FR6809TargetLowering::shouldExpandAtomicRMWInIR(const AtomicRMWInst *) const {
  return AtomicExpansionKind::NotAtomic;
}
TargetLoweringBase::AtomicExpansionKind
FR6809TargetLowering::shouldExpandAtomicCmpXchgInIR(
    const AtomicCmpXchgInst *) const {
  return AtomicExpansionKind::NotAtomic;
}

SDValue FR6809TargetLowering::LowerOperation(SDValue Op,
                                             SelectionDAG &DAG) const {
  switch (Op.getOpcode()) {
  case ISD::SHL: // FALLTHROUGH
  case ISD::SRL:
  case ISD::SRA:              return LowerShifts(Op, DAG);
  case ISD::MUL:              return LowerMUL(Op, DAG);
  case ISD::AND:              // FALLTHROUGH
  case ISD::TRUNCATE:         return LowerBitField(Op, DAG);
  case ISD::CTLZ:             // FALLTHROUGH
  case ISD::CTLZ_ZERO_POISON:
  case ISD::CTPOP:            return LowerCountOp(Op, DAG);
  case ISD::UMULO:            // FALLTHROUGH
  case ISD::SMULO:            return LowerXMULO(Op, DAG);
  case ISD::UDIVREM:          // FALLTHROUGH
  case ISD::SDIVREM:          return LowerDIVREM(Op, DAG);
  case ISD::GlobalAddress:    return LowerGlobalAddress(Op, DAG);
  case ISD::BlockAddress:     return LowerBlockAddress(Op, DAG);
  case ISD::ExternalSymbol:   return LowerExternalSymbol(Op, DAG);
  case ISD::Constant:         return LowerConstantI128(Op, DAG);
  case ISD::SETCC:            return LowerSETCC(Op, DAG);
  case ISD::FADD:             return LowerFP16Binop(Op, DAG, "__fp16_add");
  case ISD::FSUB:             return LowerFP16Binop(Op, DAG, "__fp16_sub");
  case ISD::FMUL:             return LowerFP16Binop(Op, DAG, "__fp16_mul");
  case ISD::FDIV:             return LowerFP16Binop(Op, DAG, "__fp16_div");
  case ISD::FSQRT:            return LowerFP16Unary(Op, DAG, "__fp16_sqrt",
                                                    MVT::f16);
  case ISD::SINT_TO_FP:       // FALLTHROUGH
  case ISD::UINT_TO_FP:       return LowerIntToFP16(Op, DAG);
  case ISD::FP_TO_SINT:       // FALLTHROUGH
  case ISD::FP_TO_UINT:       return LowerFP16ToInt(Op, DAG);
  case ISD::SELECT:           return LowerFP16Select(Op, DAG);
  case ISD::EXTRACT_VECTOR_ELT:
  case ISD::INSERT_VECTOR_ELT: {
    // v4f16 lanes: constant index = legal (sub-register patterns); otherwise
    // no node, so the legalizer expands it through a stack temporary.
    unsigned IdxOp = Op.getOpcode() == ISD::EXTRACT_VECTOR_ELT ? 1 : 2;
    if (isa<ConstantSDNode>(Op.getOperand(IdxOp)))
      return Op;
    return SDValue();
  }
  case ISD::BR_CC:            return LowerBR_CC(Op, DAG);
  case ISD::SELECT_CC:        return LowerSELECT_CC(Op, DAG);
  case ISD::SIGN_EXTEND:      return LowerSIGN_EXTEND(Op, DAG);
  case ISD::RETURNADDR:       return LowerRETURNADDR(Op, DAG);
  case ISD::FRAMEADDR:        return LowerFRAMEADDR(Op, DAG);
  case ISD::VASTART:          return LowerVASTART(Op, DAG);
  case ISD::JumpTable:        return LowerJumpTable(Op, DAG);
  case ISD::BR_JT:            return LowerBR_JT(Op, DAG);
  case ISD::BRIND:            return LowerBRIND(Op, DAG);
  case ISD::DYNAMIC_STACKALLOC: return LowerDYNAMIC_STACKALLOC(Op, DAG);
  // The value of stacksave (a pointer, i32) is S itself, 16 bits; the generic code copied S as an i32.
  case ISD::STACKSAVE: {
    SDLoc DL(Op);
    SDValue SP = DAG.getCopyFromReg(Op.getOperand(0), DL, FR6809::S, MVT::i16);
    return DAG.getMergeValues({DAG.getNode(ISD::ZERO_EXTEND, DL, MVT::i32, SP), SP.getValue(1)}, DL);
  }
  case ISD::STACKRESTORE: {
    SDLoc DL(Op);
    return DAG.getCopyToReg(Op.getOperand(0), DL, FR6809::S,
                            DAG.getNode(ISD::TRUNCATE, DL, MVT::i16, Op.getOperand(1)));
  }
  default:
    llvm_unreachable("unimplemented operand");
  }
}

// Build a call to one of the FP16 FPU helpers (fr6809_rt.s __fp16_*). The helper
// drives the MMIO FPU ($FF80-$FF87) and returns its 16-bit result; operands and
// result ride GR16 (R0/R1 -> R0) per the normal VM ABI. The helper ABI is 16-bit
// throughout, so the only IR types involved are half and i16.
SDValue FR6809TargetLowering::LowerFP16Call(const SDLoc &DL, SelectionDAG &DAG,
                                            const char *Name, MVT RetVT,
                                            ArrayRef<SDValue> Ops) const {
  LLVMContext &Ctx = *DAG.getContext();
  auto IrTy = [&](MVT VT) -> Type * {
    if (VT == MVT::i32)                  // rt_fpconv.s (__fp16_l2h / ul2h / h2l)
      return Type::getInt32Ty(Ctx);
    return VT == MVT::f16 ? Type::getHalfTy(Ctx) : Type::getInt16Ty(Ctx);
  };
  TargetLowering::ArgListTy Args;
  for (SDValue O : Ops) {
    // The FPU helpers take 16-bit operands; widen/narrow a stray integer width
    // (e.g. sitofp from i8) to i16 first.
    if (O.getValueType().isInteger() && O.getValueType() != MVT::i16 &&
        O.getValueType() != MVT::i32)
      O = DAG.getSExtOrTrunc(O, DL, MVT::i16);
    Args.emplace_back(O, IrTy(O.getSimpleValueType()));
  }
  SDValue Callee =
      DAG.getExternalSymbol(Name, getPointerTy(DAG.getDataLayout()));
  TargetLowering::CallLoweringInfo CLI(DAG);
  CLI.setDebugLoc(DL).setChain(DAG.getEntryNode()).setLibCallee(
      CallingConv::C, IrTy(RetVT), Callee, std::move(Args));
  return LowerCallTo(CLI).first;
}

SDValue FR6809TargetLowering::LowerFP16Binop(SDValue Op, SelectionDAG &DAG,
                                             const char *Name) const {
  return LowerFP16Call(SDLoc(Op), DAG, Name, MVT::f16,
                       {Op.getOperand(0), Op.getOperand(1)});
}

// sqrt (f16->f16), sitofp (i16->f16, I2H) and fptosi (f16->i16, H2I).
SDValue FR6809TargetLowering::LowerFP16Unary(SDValue Op, SelectionDAG &DAG,
                                             const char *Name,
                                             MVT RetVT) const {
  return LowerFP16Call(SDLoc(Op), DAG, Name, RetVT, {Op.getOperand(0)});
}

// fp16 compare predicate -> the one-hot class set of the hardware CMP
// {bit0 LT, bit1 EQ, bit2 GT, bit3 UN} that makes it true. The don't-care-NaN
// forms (SETLT ...) are taken as ordered, SETNE as "not equal" (incl. NaN).
static unsigned fp16CmpMask(ISD::CondCode CC) {
  enum { LT = 1, EQ = 2, GT = 4, UN = 8 };
  switch (CC) {
  case ISD::SETOEQ: case ISD::SETEQ: return EQ;
  case ISD::SETOGT: case ISD::SETGT: return GT;
  case ISD::SETOGE: case ISD::SETGE: return GT | EQ;
  case ISD::SETOLT: case ISD::SETLT: return LT;
  case ISD::SETOLE: case ISD::SETLE: return LT | EQ;
  case ISD::SETONE:                  return LT | GT;
  case ISD::SETO:                    return LT | EQ | GT;
  case ISD::SETUEQ:                  return EQ | UN;
  case ISD::SETUGT:                  return GT | UN;
  case ISD::SETUGE:                  return GT | EQ | UN;
  case ISD::SETULT:                  return LT | UN;
  case ISD::SETULE:                  return LT | EQ | UN;
  case ISD::SETUNE: case ISD::SETNE: return LT | GT | UN;
  case ISD::SETUO:                   return UN;
  case ISD::SETTRUE: case ISD::SETTRUE2: return LT | EQ | GT | UN;
  default:                           return 0;   // SETFALSE
  }
}

// doremi-kintex fp16 SIMD: a v4f16 vselect on v4f16 compares becomes VSELCC
// nodes (a SIMD CMP + per-lane copies, FR6809InstrInfo.td), before type
// legalisation would scalarise the v4i1 compares into FPU-helper calls.
// The generic combiner merges nested selects that pick the same value into
// one select on (or c1, c2) etc., so the condition is decomposed here:
//   (c1 | c2) ? x : y  ->  c1 ? x : (c2 ? x : y)
//   (c1 & c2) ? x : y  ->  c1 ? (c2 ? x : y) : y
//   !c ? x : y         ->  c ? y : x
//   (c ? a : b) ? x : y -> c ? (a ? x : y) : (b ? x : y)   (v4i1 select, e.g.
//                          `select c, true, d` = a poison-safe logical or)
//   all-ones / all-zeros -> x / y
// Anything else (a mask that is not built from v4f16 compares) is left alone.
static SDValue buildVSelCC(SelectionDAG &DAG, const SDLoc &DL, SDValue C,
                           SDValue X, SDValue Y, unsigned Depth) {
  if (Depth > 8)
    return SDValue();
  if (ISD::isBuildVectorAllOnes(C.getNode()))
    return X;
  if (ISD::isBuildVectorAllZeros(C.getNode()))
    return Y;
  switch (C.getOpcode()) {
  case ISD::VSELECT: {
    SDValue A = buildVSelCC(DAG, DL, C.getOperand(1), X, Y, Depth + 1);
    SDValue B = A ? buildVSelCC(DAG, DL, C.getOperand(2), X, Y, Depth + 1)
                  : SDValue();
    return B ? buildVSelCC(DAG, DL, C.getOperand(0), A, B, Depth + 1)
             : SDValue();
  }
  case ISD::SETCC: {
    if (C.getOperand(0).getValueType() != MVT::v4f16)
      return SDValue();
    ISD::CondCode CC = cast<CondCodeSDNode>(C.getOperand(2))->get();
    return DAG.getNode(FR6809ISD::VSELCC, DL, MVT::v4f16, C.getOperand(0),
                       C.getOperand(1), X, Y,
                       DAG.getTargetConstant(fp16CmpMask(CC), DL, MVT::i8));
  }
  case ISD::OR: {
    SDValue In = buildVSelCC(DAG, DL, C.getOperand(1), X, Y, Depth + 1);
    return In ? buildVSelCC(DAG, DL, C.getOperand(0), X, In, Depth + 1)
              : SDValue();
  }
  case ISD::AND: {
    SDValue In = buildVSelCC(DAG, DL, C.getOperand(1), X, Y, Depth + 1);
    return In ? buildVSelCC(DAG, DL, C.getOperand(0), In, Y, Depth + 1)
              : SDValue();
  }
  case ISD::XOR:
    if (ISD::isBuildVectorAllOnes(C.getOperand(1).getNode()))
      return buildVSelCC(DAG, DL, C.getOperand(0), Y, X, Depth + 1);
    if (ISD::isBuildVectorAllOnes(C.getOperand(0).getNode()))
      return buildVSelCC(DAG, DL, C.getOperand(1), Y, X, Depth + 1);
    return SDValue();
  default:
    return SDValue();
  }
}

SDValue FR6809TargetLowering::PerformDAGCombine(SDNode *N,
                                                DAGCombinerInfo &DCI) const {
  EVT VT = N->getValueType(0);
  SelectionDAG &DAG = DCI.DAG;
  SDLoc DL(N);
  // 1 / sqrt(x) on v4f16 -> RSQ (SQRT then DIV in the unit, same rounding).
  if (N->getOpcode() == ISD::FDIV) {
    if (VT != MVT::v4f16)
      return SDValue();
    SDValue Num = N->getOperand(0), Den = N->getOperand(1);
    auto *BV = dyn_cast<BuildVectorSDNode>(Num);
    ConstantFPSDNode *One = BV ? BV->getConstantFPSplatNode() : nullptr;
    if (One && One->isExactlyValue(1.0) && Den.getOpcode() == ISD::FSQRT &&
        Den.hasOneUse())
      return DAG.getNode(FR6809ISD::VRSQ, DL, VT, Den.getOperand(0));
    return SDValue();
  }
  if (N->getOpcode() != ISD::VSELECT)
    return SDValue();
  if (VT == MVT::v4f16)
    return buildVSelCC(DAG, DL, N->getOperand(0), N->getOperand(1),
                       N->getOperand(2), 0);
  // A select of the bit patterns (v4i16, e.g. a half4 later read through a
  // union) on v4f16 compares: select in v4f16 and bitcast back.
  if (VT == MVT::v4i16) {
    SDValue R = buildVSelCC(DAG, DL, N->getOperand(0),
                            DAG.getBitcast(MVT::v4f16, N->getOperand(1)),
                            DAG.getBitcast(MVT::v4f16, N->getOperand(2)), 0);
    return R ? DAG.getBitcast(MVT::v4i16, R) : SDValue();
  }
  return SDValue();
}

// Integer (i8 / i16 / i32, signed or not) -> half. The FPU's I2H takes a signed
// 16-bit integer; a value known to fit goes straight to it, anything else to
// rt_fpconv.s, which rounds correctly up to the half overflow threshold.
// (2026-12-19: i32 for +int32 and `long`; unsigned i16 used to halve the value
// and drop the low bit, which mis-rounded e.g. 32785.)
SDValue FR6809TargetLowering::LowerIntToFP16(SDValue Op,
                                             SelectionDAG &DAG) const {
  SDLoc DL(Op);
  if (Op.getValueType() != MVT::f16)
    return SDValue();
  SDValue X = Op.getOperand(0);
  EVT VT = X.getValueType();
  bool Signed = Op.getOpcode() == ISD::SINT_TO_FP;
  if (VT != MVT::i32 && !(VT.isInteger() && VT.bitsLE(MVT::i16)))
    return SDValue();
  bool NonNeg = !Signed && (Op->getFlags().hasNonNeg() || DAG.SignBitIsZero(X));
  bool Fits;
  if (VT.bitsLT(MVT::i16))
    Fits = true;
  else if (VT == MVT::i16)
    Fits = Signed || NonNeg;
  else
    Fits = (Signed || NonNeg) && DAG.ComputeNumSignBits(X) > 16;
  if (Fits) {
    X = Signed ? DAG.getSExtOrTrunc(X, DL, MVT::i16)
               : DAG.getZExtOrTrunc(X, DL, MVT::i16);
    return LowerFP16Call(DL, DAG, "__fp16_i2h", MVT::f16, {X});
  }
  if (VT == MVT::i16)
    X = DAG.getNode(ISD::ZERO_EXTEND, DL, MVT::i32, X);
  return LowerFP16Call(DL, DAG, Signed || NonNeg ? "__fp16_l2h" : "__fp16_ul2h",
                       MVT::f16, {X});
}

// half -> integer, truncating. H2I saturates at the signed 16-bit range; u16
// and 32-bit results need the rest of half's range (65504): rt_fpconv.s.
SDValue FR6809TargetLowering::LowerFP16ToInt(SDValue Op,
                                             SelectionDAG &DAG) const {
  SDLoc DL(Op);
  SDValue X = Op.getOperand(0);
  EVT VT = Op.getValueType();
  if (X.getValueType() != MVT::f16 || !VT.isInteger() || VT.bitsGT(MVT::i32))
    return SDValue();
  bool Signed = Op.getOpcode() == ISD::FP_TO_SINT;
  if (VT.bitsLT(MVT::i16) || (VT == MVT::i16 && Signed))
    return DAG.getSExtOrTrunc(
        LowerFP16Call(DL, DAG, "__fp16_h2i", MVT::i16, {X}), DL, VT);
  return DAG.getSExtOrTrunc(
      LowerFP16Call(DL, DAG, "__fp16_h2l", MVT::i32, {X}), DL, VT);
}

// If this is a half comparison, rewrite (LHS, RHS, CC) into an equivalent
// integer test on the FPU CMP one-hot class {bit0=LT, bit1=EQ, bit2=GT,
// bit3=UN}: LHS becomes (onehot & predicate-mask), RHS becomes 0 and CC becomes
// SETGT (the masked value is small and non-negative, so `> 0` == `!= 0` but
// avoids the equality flag path). Returns true if it rewrote. Shared by SETCC /
// BR_CC / SELECT_CC, whose half operands otherwise reach the integer EmitCMP.
bool FR6809TargetLowering::rewriteF16Compare(SDValue &LHS, SDValue &RHS,
                                             ISD::CondCode &CC, const SDLoc &DL,
                                             SelectionDAG &DAG) const {
  if (LHS.getValueType() != MVT::f16)
    return false;

  // Same table as the v4f16 select (fp16CmpMask): it also covers the
  // don't-care-NaN forms (SETLT ...), which used to hit llvm_unreachable here.
  unsigned Mask = fp16CmpMask(CC);

  SDValue OneHot = LowerFP16Call(DL, DAG, "__fp16_cmp", MVT::i16, {LHS, RHS});
  LHS = DAG.getNode(ISD::AND, DL, MVT::i16, OneHot,
                    DAG.getConstant(Mask, DL, MVT::i16));
  RHS = DAG.getConstant(0, DL, MVT::i16);
  CC = ISD::SETGT;
  return true;
}

// A half select is just an i16 select on the bit patterns (the FR16/GR16 views
// share the register, so the bitcasts are free).
SDValue FR6809TargetLowering::LowerFP16Select(SDValue Op,
                                              SelectionDAG &DAG) const {
  SDLoc DL(Op);
  SDValue Cond = Op.getOperand(0);
  SDValue T = DAG.getNode(ISD::BITCAST, DL, MVT::i16, Op.getOperand(1));
  SDValue F = DAG.getNode(ISD::BITCAST, DL, MVT::i16, Op.getOperand(2));
  SDValue Sel = DAG.getNode(ISD::SELECT, DL, MVT::i16, Cond, T, F);
  return DAG.getNode(ISD::BITCAST, DL, MVT::f16, Sel);
}

// Define non profitable transforms into shifts
bool FR6809TargetLowering::shouldAvoidTransformToShift(EVT VT,
                                                       unsigned Amount) const {
  return !(Amount == 8 || Amount == 9 || Amount<=2);
}

// Implemented to verify test case assertions in
// tests/codegen/fr6809/shift-amount-threshold-b.ll
bool FR6809TargetLowering::isLegalICmpImmediate(int64_t Immed) const {
  if (FR6809NoLegalImmediate)
    return Immed >= -32 && Immed < 32;
  return TargetLowering::isLegalICmpImmediate(Immed);
}

// An access goes through one 32-bit pointer, plus a constant the window reaches
// (SelectPtrOff; 0..4080), or through a constant address. Adding an index is
// never free.
bool FR6809TargetLowering::isLegalAddressingMode(const DataLayout &DL,
                                                 const AddrMode &AM, Type *Ty,
                                                 unsigned AS,
                                                 Instruction *I) const {
  if (AM.ScalableOffset)
    return false;
  if (AM.Scale == 1 && !AM.HasBaseReg)       // 1 * r is just r
    return !AM.BaseGV && AM.BaseOffs >= 0 && AM.BaseOffs <= 4080;
  if (AM.Scale != 0)
    return false;
  if (AM.BaseGV)
    return !AM.HasBaseReg;
  return !AM.HasBaseReg || (AM.BaseOffs >= 0 && AM.BaseOffs <= 4080);
}

//===----------------------------------------------------------------------===//
//                       FR6809 Inline Assembly Support
//===----------------------------------------------------------------------===//

/// getConstraintType - Given a constraint letter, return the type of
/// constraint it is for this target.
TargetLowering::ConstraintType
FR6809TargetLowering::getConstraintType(StringRef Constraint) const {
  if (Constraint.size() == 1) {
    switch (Constraint[0]) {
    case 'r':
      return C_RegisterClass;
    default:
      break;
    }
  }
  return TargetLowering::getConstraintType(Constraint);
}

std::pair<unsigned, const TargetRegisterClass *>
FR6809TargetLowering::getRegForInlineAsmConstraint(
    const TargetRegisterInfo *TRI, StringRef Constraint, MVT VT) const {
  if (Constraint.size() == 1) {
    // GCC Constraint Letters
    switch (Constraint[0]) {
    default: break;
    case 'r':   // GENERAL_REGS
      // The class of the value's own width: with GR16 for everything an i32 lost its high word (2026-12-20,
      // gcc.c-torture pr49279).
      if (VT == MVT::i8 || VT == MVT::i1)
        return std::make_pair(0U, &FR6809::GR8RegClass);
      if (VT == MVT::i32 || VT == MVT::f32)
        return std::make_pair(0U, &FR6809::GR32RegClass);
      if (VT == MVT::i64 || VT == MVT::f64)
        return std::make_pair(0U, &FR6809::GR64RegClass);
      if (VT == MVT::i128)
        return std::make_pair(0U, &FR6809::GR128RegClass);
      if (VT == MVT::v4f16)
        return std::make_pair(0U, &FR6809::VR64RegClass);
      if (VT == MVT::f16)
        return std::make_pair(0U, &FR6809::FR16RegClass);

      return std::make_pair(0U, &FR6809::GR16RegClass);
    }
  }

  return TargetLowering::getRegForInlineAsmConstraint(TRI, Constraint, VT);
}

//===----------------------------------------------------------------------===//
//                      Calling Convention Implementation
//===----------------------------------------------------------------------===//

#include "FR6809GenCallingConv.inc"

/// For each argument in a function store the number of pieces it is composed
/// of.
template<typename ArgT>
static void ParseFunctionArgs(const SmallVectorImpl<ArgT> &Args,
                              SmallVectorImpl<unsigned> &Out) {
  unsigned CurrentArgIndex;

  if (Args.empty())
    return;

  CurrentArgIndex = Args[0].OrigArgIndex;
  Out.push_back(0);

  for (auto &Arg : Args) {
    if (CurrentArgIndex == Arg.OrigArgIndex) {
      Out.back() += 1;
    } else {
      Out.push_back(1);
      CurrentArgIndex = Arg.OrigArgIndex;
    }
  }
}

// Where the caller passes the physical address of the outgoing stack arguments
// (R14:R15: caller-saved, and never an argument register in a call that has
// stack arguments, save the second half of an i128 pair, which uses R8-R15 only
// when nothing is left for the stack).
static constexpr MCPhysReg StackArgPtrReg = FR6809::P7;

static void AnalyzeVarArgs(CCState &State,
                           const SmallVectorImpl<ISD::OutputArg> &Outs) {
  State.AnalyzeCallOperands(Outs, CC_FR6809_AssignStack);
}

static void AnalyzeVarArgs(CCState &State,
                           const SmallVectorImpl<ISD::InputArg> &Ins) {
  State.AnalyzeFormalArguments(Ins, CC_FR6809_AssignStack);
}

/// Analyze incoming and outgoing function arguments. We need custom C++ code
/// to handle special constraints in the ABI like reversing the order of the
/// pieces of splitted arguments. In addition, all pieces of a certain argument
/// have to be passed either using registers or the stack but never mixing both.
template<typename ArgT>
static void AnalyzeArguments(CCState &State,
                             SmallVectorImpl<CCValAssign> &ArgLocs,
                             const SmallVectorImpl<ArgT> &Args) {
  // VM ABI: integer arguments are passed in the imaginary registers R0..R7
  // (i.e. fixed direct-page slots). Overflow goes on the stack. These are
  // ordinary GR16 registers, so the formal-argument copies are handled by the
  // normal imaginary<->imaginary copyPhysReg path.
  static const MCPhysReg CRegList[] = {
    FR6809::R0, FR6809::R1, FR6809::R2, FR6809::R3,
    FR6809::R4, FR6809::R5, FR6809::R6, FR6809::R7
  };
  static const unsigned CNbRegs = std::size(CRegList);
  // 32-bit pointer arguments travel in the imaginary 32-bit pointer carriers.
  // Each P#i aliases R(2i):R(2i+1), so CCState's alias tracking keeps these in
  // step with the 16-bit RegList above (allocating R0 also retires P0).
  static const MCPhysReg PRegList[] = {
    FR6809::P0, FR6809::P1, FR6809::P2, FR6809::P3
  };
  // 64-bit (long) arguments travel whole in the imaginary 64-bit carriers.
  // Each Q#i aliases R(4i)..R(4i+3), so allocating one retires four RegList
  // slots (kept in step via the manual RegsLeft shadow below).
  static const MCPhysReg QRegList[] = {
    FR6809::Q0, FR6809::Q1
  };
  // 128-bit arguments travel whole in an O carrier (aliases eight RegList
  // slots = 16 R registers).
  static const MCPhysReg ORegList[] = {
    FR6809::O0, FR6809::O1
  };
  static const MCPhysReg BuiltinRegList[] = {
    FR6809::R0, FR6809::R1, FR6809::R2, FR6809::R3,
    FR6809::R4, FR6809::R5, FR6809::R6, FR6809::R7
  };
  static const unsigned BuiltinNbRegs = std::size(BuiltinRegList);

  ArrayRef<MCPhysReg> RegList;
  unsigned NbRegs;

  bool Builtin = (State.getCallingConv() == CallingConv::FR6809_BUILTIN);
  if (Builtin) {
    RegList = BuiltinRegList;
    NbRegs = BuiltinNbRegs;
  } else {
    RegList = CRegList;
    NbRegs = CNbRegs;
  }

  if (State.isVarArg()) {
    AnalyzeVarArgs(State, Args);
    return;
  }

  SmallVector<unsigned, 4> ArgsParts;
  ParseFunctionArgs(Args, ArgsParts);

  if (Builtin) {
    assert(ArgsParts.size() == 2 &&
        "Builtin calling convention requires two arguments");
  }

  unsigned RegsLeft = NbRegs;
  bool UsedStack = false;
  unsigned ValNo = 0;

  // A wide piece (byval, i32, i64, i128) is placed one at a time: an argument of several of them (an int vector
  // split in i32s) takes several turns. It used to get one location only (2026-12-20, gcc.c-torture 20050316).
  for (unsigned i = 0; ValNo != Args.size();) {
    unsigned Parts = ArgsParts[i];
    if (--ArgsParts[i] == 0)
      ++i;
    MVT ArgVT = Args[ValNo].VT;
    ISD::ArgFlagsTy ArgFlags = Args[ValNo].Flags;
    Type *OrigTy = Args[ValNo].OrigTy;
    MVT LocVT = ArgVT;
    CCValAssign::LocInfo LocInfo = CCValAssign::Full;

    // Promote i8 to i16
    if (LocVT == MVT::i8) {
      LocVT = MVT::i16;
      if (ArgFlags.isSExt())
          LocInfo = CCValAssign::SExt;
      else if (ArgFlags.isZExt())
          LocInfo = CCValAssign::ZExt;
      else
          LocInfo = CCValAssign::AExt;
    }

    // Handle byval arguments
    if (ArgFlags.isByVal()) {
      State.HandleByVal(ValNo++, ArgVT, LocVT, LocInfo, 2, Align(2), ArgFlags);
      continue;
    }

    // i32 = a 32-bit flat physical pointer: pass it whole in one P register
    // (an imaginary 32-bit pointer carrier), spilling to the stack if none are
    // left. Pointers are never split into 16-bit halves at the ABI boundary.
    if (ArgVT == MVT::i32) {
      if (!UsedStack) {
        if (MCRegister Reg = State.AllocateReg(PRegList)) {
          State.addLoc(CCValAssign::getReg(ValNo++, ArgVT, Reg, LocVT, LocInfo));
          // One P register retires two 16-bit RegList slots (it aliases them);
          // keep the manual RegsLeft shadow in step.
          RegsLeft -= std::min(RegsLeft, 2u);
          continue;
        }
      }
      UsedStack = true;
      CC_FR6809_AssignStack(ValNo++, ArgVT, LocVT, LocInfo, ArgFlags, OrigTy,
                            State);
      continue;
    }

    // i64 = a long: pass it whole in one Q register (aliasing four 16-bit
    // RegList slots), spilling to the stack if none are left. Never split.
    // A v4f16 (FeatureSIMD16) is the same 8 bytes in the same Q carriers.
    if (ArgVT == MVT::i64 || ArgVT == MVT::v4f16) {
      if (!UsedStack && RegsLeft >= 4) {
        if (MCRegister Reg = State.AllocateReg(QRegList)) {
          State.addLoc(CCValAssign::getReg(ValNo++, ArgVT, Reg, LocVT, LocInfo));
          RegsLeft -= std::min(RegsLeft, 4u);
          continue;
        }
      }
      UsedStack = true;
      CC_FR6809_AssignStack(ValNo++, ArgVT, LocVT, LocInfo, ArgFlags, OrigTy,
                            State);
      continue;
    }

    // i128: pass it whole in one O register (aliasing eight 16-bit RegList
    // slots), spilling to the stack if none are left. Never split.
    if (ArgVT == MVT::i128) {
      if (!UsedStack && RegsLeft >= 8) {
        if (MCRegister Reg = State.AllocateReg(ORegList)) {
          State.addLoc(CCValAssign::getReg(ValNo++, ArgVT, Reg, LocVT, LocInfo));
          RegsLeft -= std::min(RegsLeft, 8u);
          continue;
        }
      }
      UsedStack = true;
      CC_FR6809_AssignStack(ValNo++, ArgVT, LocVT, LocInfo, ArgFlags, OrigTy,
                            State);
      continue;
    }

    if (Parts > 1)              // the small ones are placed together, below
      ++i;

    if (Builtin) {
      assert(Parts == 4 &&
          "Builtin calling convention requires 64-bit arguments");
    }

    if (!UsedStack && Parts == 2 && RegsLeft == 1) {
      // Special case for 32-bit register split, see EABI section 3.3.3
      MCRegister Reg = State.AllocateReg(RegList);
      State.addLoc(CCValAssign::getReg(ValNo++, ArgVT, Reg, LocVT, LocInfo));
      RegsLeft -= 1;

      UsedStack = true;
      CC_FR6809_AssignStack(ValNo++, ArgVT, LocVT, LocInfo, ArgFlags, OrigTy,
                            State);
    } else if (Parts <= RegsLeft) {
      for (unsigned j = 0; j < Parts; j++) {
        MCRegister Reg = State.AllocateReg(RegList);
        State.addLoc(CCValAssign::getReg(ValNo++, ArgVT, Reg, LocVT, LocInfo));
        RegsLeft--;
      }
    } else {
      UsedStack = true;
      for (unsigned j = 0; j < Parts; j++)
        CC_FR6809_AssignStack(ValNo++, ArgVT, LocVT, LocInfo, ArgFlags, OrigTy,
                              State);
    }
  }
}

static void AnalyzeRetResult(CCState &State,
                             const SmallVectorImpl<ISD::InputArg> &Ins) {
  State.AnalyzeCallResult(Ins, RetCC_FR6809);
}

static void AnalyzeRetResult(CCState &State,
                             const SmallVectorImpl<ISD::OutputArg> &Outs) {
  State.AnalyzeReturn(Outs, RetCC_FR6809);
}

template<typename ArgT>
static void AnalyzeReturnValues(CCState &State,
                                SmallVectorImpl<CCValAssign> &RVLocs,
                                const SmallVectorImpl<ArgT> &Args) {
  AnalyzeRetResult(State, Args);
}

SDValue FR6809TargetLowering::LowerFormalArguments(
    SDValue Chain, CallingConv::ID CallConv, bool isVarArg,
    const SmallVectorImpl<ISD::InputArg> &Ins, const SDLoc &dl,
    SelectionDAG &DAG, SmallVectorImpl<SDValue> &InVals) const {

  switch (CallConv) {
  default:
    report_fatal_error("Unsupported calling convention");
  case CallingConv::C:
  case CallingConv::Fast:
    return LowerCCCArguments(Chain, CallConv, isVarArg, Ins, dl, DAG, InVals);
  case CallingConv::FR6809_INTR:
    if (Ins.empty())
      return Chain;
    report_fatal_error("ISRs cannot have arguments");
  }
}

SDValue
FR6809TargetLowering::LowerCall(TargetLowering::CallLoweringInfo &CLI,
                                SmallVectorImpl<SDValue> &InVals) const {
  SelectionDAG &DAG                     = CLI.DAG;
  SDLoc &dl                             = CLI.DL;
  SmallVectorImpl<ISD::OutputArg> &Outs = CLI.Outs;
  SmallVectorImpl<SDValue> &OutVals     = CLI.OutVals;
  SmallVectorImpl<ISD::InputArg> &Ins   = CLI.Ins;
  SDValue Chain                         = CLI.Chain;
  SDValue Callee                        = CLI.Callee;
  bool &isTailCall                      = CLI.IsTailCall;
  CallingConv::ID CallConv              = CLI.CallConv;
  bool isVarArg                         = CLI.IsVarArg;

  // FR6809 target does not yet support tail call optimization.
  isTailCall = false;

  switch (CallConv) {
  default:
    report_fatal_error("Unsupported calling convention");
  case CallingConv::FR6809_BUILTIN:
  case CallingConv::Fast:
  case CallingConv::C:
    return LowerCCCCallTo(Chain, Callee, CallConv, isVarArg, isTailCall,
                          Outs, OutVals, Ins, dl, DAG, InVals);
  case CallingConv::FR6809_INTR:
    report_fatal_error("ISRs cannot be called directly");
  }
}

/// LowerCCCArguments - transform physical registers into virtual registers and
/// generate load operations for arguments places on the stack.
// FIXME: struct return stuff
SDValue FR6809TargetLowering::LowerCCCArguments(
    SDValue Chain, CallingConv::ID CallConv, bool isVarArg,
    const SmallVectorImpl<ISD::InputArg> &Ins, const SDLoc &dl,
    SelectionDAG &DAG, SmallVectorImpl<SDValue> &InVals) const {
  MachineFunction &MF = DAG.getMachineFunction();
  MachineRegisterInfo &RegInfo = MF.getRegInfo();
  FR6809MachineFunctionInfo *FuncInfo = MF.getInfo<FR6809MachineFunctionInfo>();

  // Assign locations to all of the incoming arguments.
  SmallVector<CCValAssign, 16> ArgLocs;
  CCState CCInfo(CallConv, isVarArg, DAG.getMachineFunction(), ArgLocs,
                 *DAG.getContext());
  AnalyzeArguments(CCInfo, ArgLocs, Ins);

  // Stack arguments are reached through a pointer to them that the caller passes
  // in P7 (StackArgPtrReg), not at an offset from this function's own S: in the
  // all-far model the far-call trampoline (rt_farcall.s) leaves its own bytes --
  // how many depends on the callee's page count -- between the arguments and the
  // return address (2026-12-19: printf saw garbage in DOOM).
  Register ArgPtrVReg;
  SDValue ArgPtr;
  if (isVarArg || any_of(ArgLocs, [](const CCValAssign &VA) { return VA.isMemLoc(); })) {
    ArgPtrVReg = RegInfo.createVirtualRegister(&FR6809::GR32RegClass);
    RegInfo.addLiveIn(StackArgPtrReg, ArgPtrVReg);
    ArgPtr = DAG.getCopyFromReg(DAG.getEntryNode(), dl, ArgPtrVReg, MVT::i32);
  }
  auto StackArgAddr = [&](int64_t Offset) {
    return Offset ? DAG.getNode(ISD::ADD, dl, MVT::i32, ArgPtr,
                                DAG.getConstant(Offset, dl, MVT::i32))
                  : ArgPtr;
  };
  if (isVarArg) {
    FuncInfo->setVarArgsPtrReg(ArgPtrVReg);
    FuncInfo->setVarArgsOffset(CCInfo.getStackSize());
  }

  for (unsigned i = 0, e = ArgLocs.size(); i != e; ++i) {
    CCValAssign &VA = ArgLocs[i];
    if (VA.isRegLoc()) {
      // Arguments passed in registers
      EVT RegVT = VA.getLocVT();
      switch (RegVT.getSimpleVT().SimpleTy) {
      default:
        {
#ifndef NDEBUG
          errs() << "LowerFormalArguments Unhandled argument type: "
                 << RegVT << "\n";
#endif
          llvm_unreachable(nullptr);
        }
      case MVT::i32: {
        // 32-bit pointer argument arrives whole in a P register.
        Register VReg = RegInfo.createVirtualRegister(&FR6809::GR32RegClass);
        RegInfo.addLiveIn(VA.getLocReg(), VReg);
        InVals.push_back(DAG.getCopyFromReg(Chain, dl, VReg, RegVT));
        break;
      }
      case MVT::i64: {
        // 64-bit (long) argument arrives whole in a Q register.
        Register VReg = RegInfo.createVirtualRegister(&FR6809::GR64RegClass);
        RegInfo.addLiveIn(VA.getLocReg(), VReg);
        InVals.push_back(DAG.getCopyFromReg(Chain, dl, VReg, RegVT));
        break;
      }
      case MVT::v4f16: {
        // v4f16 (FeatureSIMD16) arrives whole in a Q register, like i64.
        Register VReg = RegInfo.createVirtualRegister(&FR6809::VR64RegClass);
        RegInfo.addLiveIn(VA.getLocReg(), VReg);
        InVals.push_back(DAG.getCopyFromReg(Chain, dl, VReg, RegVT));
        break;
      }
      case MVT::i128: {
        // 128-bit argument arrives whole in an O register.
        Register VReg = RegInfo.createVirtualRegister(&FR6809::GR128RegClass);
        RegInfo.addLiveIn(VA.getLocReg(), VReg);
        InVals.push_back(DAG.getCopyFromReg(Chain, dl, VReg, RegVT));
        break;
      }
      case MVT::f16:
      case MVT::i16:
        const TargetRegisterClass *RC = (RegVT == MVT::f16)
                                            ? &FR6809::FR16RegClass
                                            : &FR6809::GR16RegClass;
        Register VReg = RegInfo.createVirtualRegister(RC);
        RegInfo.addLiveIn(VA.getLocReg(), VReg);
        SDValue ArgValue = DAG.getCopyFromReg(Chain, dl, VReg, RegVT);

        // If this is an 8-bit value, it is really passed promoted to 16
        // bits. Insert an assert[sz]ext to capture this, then truncate to the
        // right size.
        if (VA.getLocInfo() == CCValAssign::SExt)
          ArgValue = DAG.getNode(ISD::AssertSext, dl, RegVT, ArgValue,
                                 DAG.getValueType(VA.getValVT()));
        else if (VA.getLocInfo() == CCValAssign::ZExt)
          ArgValue = DAG.getNode(ISD::AssertZext, dl, RegVT, ArgValue,
                                 DAG.getValueType(VA.getValVT()));

        if (VA.getLocInfo() != CCValAssign::Full)
          ArgValue = DAG.getNode(ISD::TRUNCATE, dl, VA.getValVT(), ArgValue);

        InVals.push_back(ArgValue);
      }
    } else {
      // Only arguments passed on the stack should make it here.
      assert(VA.isMemLoc());

      SDValue InVal;
      ISD::ArgFlagsTy Flags = Ins[i].Flags;

      SDValue Addr = StackArgAddr(VA.getLocMemOffset());
      if (Flags.isByVal()) {
        InVal = Addr;           // the copy the caller made
      } else {
        InVal = DAG.getLoad(VA.getLocVT(), dl, Chain, Addr, MachinePointerInfo(),
                            Align(1));
        if (VA.getLocInfo() != CCValAssign::Full)   // i8 travels as i16
          InVal = DAG.getNode(ISD::TRUNCATE, dl, VA.getValVT(), InVal);
      }

      InVals.push_back(InVal);
    }
  }

  for (unsigned i = 0, e = ArgLocs.size(); i != e; ++i) {
    if (Ins[i].Flags.isSRet()) {
      Register Reg = FuncInfo->getSRetReturnReg();
      if (!Reg) {
        // The sret pointer is a 32-bit flat physical pointer, so it lives in a
        // GR32 (P) register -- not GR16 as the MSP430 template assumed.
        Reg = MF.getRegInfo().createVirtualRegister(
            getRegClassFor(MVT::i32));
        FuncInfo->setSRetReturnReg(Reg);
      }
      SDValue Copy = DAG.getCopyToReg(DAG.getEntryNode(), dl, Reg, InVals[i]);
      Chain = DAG.getNode(ISD::TokenFactor, dl, MVT::Other, Copy, Chain);
    }
  }

  return Chain;
}

bool
FR6809TargetLowering::CanLowerReturn(CallingConv::ID CallConv,
                                     MachineFunction &MF,
                                     bool IsVarArg,
                                     const SmallVectorImpl<ISD::OutputArg> &Outs,
                                     LLVMContext &Context,
                                     const Type *RetTy) const {
  SmallVector<CCValAssign, 16> RVLocs;
  CCState CCInfo(CallConv, IsVarArg, MF, RVLocs, Context);
  return CCInfo.CheckReturn(Outs, RetCC_FR6809);
}

SDValue
FR6809TargetLowering::LowerReturn(SDValue Chain, CallingConv::ID CallConv,
                                  bool isVarArg,
                                  const SmallVectorImpl<ISD::OutputArg> &Outs,
                                  const SmallVectorImpl<SDValue> &OutVals,
                                  const SDLoc &dl, SelectionDAG &DAG) const {

  MachineFunction &MF = DAG.getMachineFunction();

  // CCValAssign - represent the assignment of the return value to a location
  SmallVector<CCValAssign, 16> RVLocs;

  // ISRs cannot return any value.
  if (CallConv == CallingConv::FR6809_INTR && !Outs.empty())
    report_fatal_error("ISRs cannot return any value");

  // CCState - Info about the registers and stack slot.
  CCState CCInfo(CallConv, isVarArg, DAG.getMachineFunction(), RVLocs,
                 *DAG.getContext());

  // Analize return values.
  AnalyzeReturnValues(CCInfo, RVLocs, Outs);

  SDValue Glue;
  SmallVector<SDValue, 4> RetOps(1, Chain);

  // Copy the result values into the output registers.
  for (unsigned i = 0; i != RVLocs.size(); ++i) {
    CCValAssign &VA = RVLocs[i];
    assert(VA.isRegLoc() && "Can only return in registers!");

    Chain = DAG.getCopyToReg(Chain, dl, VA.getLocReg(),
                             OutVals[i], Glue);

    // Guarantee that all emitted copies are stuck together,
    // avoiding something bad.
    Glue = Chain.getValue(1);
    RetOps.push_back(DAG.getRegister(VA.getLocReg(), VA.getLocVT()));
  }

  if (MF.getFunction().hasStructRetAttr()) {
    FR6809MachineFunctionInfo *FuncInfo = MF.getInfo<FR6809MachineFunctionInfo>();
    Register Reg = FuncInfo->getSRetReturnReg();

    if (!Reg)
      llvm_unreachable("sret virtual register not created in entry block");

    // Return the sret pointer in the i32 carrier P0 (the same place RetCC_FR6809
    // returns a pointer), not 16-bit D: a flat physical pointer is 32-bit wide.
    MVT PtrVT = getPointerTy(DAG.getDataLayout());
    SDValue Val =
      DAG.getCopyFromReg(Chain, dl, Reg, PtrVT);
    unsigned RetReg = FR6809::P0;

    Chain = DAG.getCopyToReg(Chain, dl, RetReg, Val, Glue);
    Glue = Chain.getValue(1);
    RetOps.push_back(DAG.getRegister(RetReg, PtrVT));
  }

  unsigned Opc = (CallConv == CallingConv::FR6809_INTR ?
                  FR6809ISD::RETI_GLUE : FR6809ISD::RET_GLUE);

  RetOps[0] = Chain;  // Update chain.

  // Add the glue if we have it.
  if (Glue.getNode())
    RetOps.push_back(Glue);

  return DAG.getNode(Opc, dl, MVT::Other, RetOps);
}

// A zeroext/signext i8 return value: how wide to extend it before the return
// calling convention assigns a register. The default (TargetLoweringBase)
// extends to getRegisterType(i32) = i32, which on the *callee* side makes
// RetCC_FR6809 place the value in the i32 carrier P0 (<2:<3, with R0 zeroed) --
// but the *caller* reads the result with its natural i8 type, which RetCC puts
// in R0's low byte. That asymmetry silently returns 0 for every non-inlined
// u8/i8-returning function. The DP GPRs are 16-bit and RetCC returns i8/i16 in
// R0 (i8 in its low byte = R0's low byte), so cap the extension at i16: the
// callee then returns in R0 and the caller's R0-low read matches. i32 (pointer)
// returns are unaffected.
EVT FR6809TargetLowering::getTypeForExtReturn(LLVMContext &Context, EVT VT,
                                              ISD::NodeType ExtendKind) const {
  if (VT.isInteger() && VT.bitsLT(MVT::i16))
    return MVT::i16;
  return VT;
}

/// LowerCCCCallTo - functions arguments are copied from virtual regs to
/// (physical regs)/(stack frame), CALLSEQ_START and CALLSEQ_END are emitted.
SDValue FR6809TargetLowering::LowerCCCCallTo(
    SDValue Chain, SDValue Callee, CallingConv::ID CallConv, bool isVarArg,
    bool isTailCall, const SmallVectorImpl<ISD::OutputArg> &Outs,
    const SmallVectorImpl<SDValue> &OutVals,
    const SmallVectorImpl<ISD::InputArg> &Ins, const SDLoc &dl,
    SelectionDAG &DAG, SmallVectorImpl<SDValue> &InVals) const {
  // Analyze operands of the call, assigning locations to each operand.
  SmallVector<CCValAssign, 16> ArgLocs;
  CCState CCInfo(CallConv, isVarArg, DAG.getMachineFunction(), ArgLocs,
                 *DAG.getContext());
  AnalyzeArguments(CCInfo, ArgLocs, Outs);

  // Get a count of how many bytes are to be pushed on the stack.
  unsigned NumBytes = CCInfo.getStackSize();
  // Outgoing stack arguments are addressed S-relative (resident, 16-bit window),
  // NOT through a 32-bit physical pointer: the hardware stack lives inside the
  // CPU's 16-bit address space. Using the i32 pointer type here would make the
  // arg store look like a far-pointer deref (PTRST*) and copy S into a GR32.
  // i16 keeps it a resident `offset,s` store (MOV*mr), like the incoming side.
  MVT PtrVT = MVT::i16;

  Chain = DAG.getCALLSEQ_START(Chain, NumBytes, 0, dl);

  SmallVector<std::pair<unsigned, SDValue>, 4> RegsToPass;
  SmallVector<SDValue, 12> MemOpChains;
  SDValue StackPtr;

  // Walk the register/memloc assignments, inserting copies/loads.
  for (unsigned i = 0, e = ArgLocs.size(); i != e; ++i) {
    CCValAssign &VA = ArgLocs[i];

    SDValue Arg = OutVals[i];

    // Promote the value if needed.
    switch (VA.getLocInfo()) {
      default: llvm_unreachable("Unknown loc info!");
      case CCValAssign::Full: break;
      case CCValAssign::SExt:
        Arg = DAG.getNode(ISD::SIGN_EXTEND, dl, VA.getLocVT(), Arg);
        break;
      case CCValAssign::ZExt:
        Arg = DAG.getNode(ISD::ZERO_EXTEND, dl, VA.getLocVT(), Arg);
        break;
      case CCValAssign::AExt:
        Arg = DAG.getNode(ISD::ANY_EXTEND, dl, VA.getLocVT(), Arg);
        break;
    }

    // Arguments that can be passed on register must be kept at RegsToPass
    // vector
    if (VA.isRegLoc()) {
      RegsToPass.push_back(std::make_pair(VA.getLocReg(), Arg));
    } else {
      assert(VA.isMemLoc());

      if (!StackPtr.getNode())
        StackPtr = DAG.getCopyFromReg(Chain, dl, FR6809::S, PtrVT);

      SDValue PtrOff =
          DAG.getNode(ISD::ADD, dl, PtrVT, StackPtr,
                      DAG.getConstant(VA.getLocMemOffset(), dl, PtrVT));

      SDValue MemOp;
      ISD::ArgFlagsTy Flags = Outs[i].Flags;

      if (Flags.isByVal()) {
        if (Flags.getByValSize() > 0xD000)
          report_fatal_error("a struct of " + Twine(Flags.getByValSize()) + " bytes passed by value: the stack is "
                             "52 KB at most", /*gen_crash_diag=*/false);
        SDValue SizeNode = DAG.getConstant(Flags.getByValSize(), dl, MVT::i16);
        Align Alignment = Flags.getNonZeroByValAlign();
        MemOp = DAG.getMemcpy(Chain, dl, PtrOff, Arg, SizeNode, Alignment,
                              Alignment,
                              /*isVolatile*/ false,
                              /*AlwaysInline=*/true,
                              /*CI=*/nullptr, std::nullopt,
                              MachinePointerInfo(), MachinePointerInfo());
      } else {
        MemOp = DAG.getStore(Chain, dl, Arg, PtrOff, MachinePointerInfo());
      }

      MemOpChains.push_back(MemOp);
    }
  }

  // Tell the callee where they are (see LowerCCCArguments). A variadic callee
  // needs it even when this call has no stack arguments.
  if (StackPtr.getNode() || isVarArg) {
    if (!StackPtr.getNode())
      StackPtr = DAG.getCopyFromReg(Chain, dl, FR6809::S, PtrVT);
    RegsToPass.push_back(std::make_pair(
        Register(StackArgPtrReg),
        SDValue(DAG.getMachineNode(FR6809::FRAMEPTRto32, dl, MVT::i32, StackPtr),
                0)));
  }

  // Transform all store nodes into one single node because all store nodes are
  // independent of each other.
  if (!MemOpChains.empty())
    Chain = DAG.getNode(ISD::TokenFactor, dl, MVT::Other, MemOpChains);

  // Build a sequence of copy-to-reg nodes chained together with token chain and
  // flag operands which copy the outgoing args into registers.  The InGlue in
  // necessary since all emitted instructions must be stuck together.
  SDValue InGlue;
  for (const auto &[Reg, N] : RegsToPass) {
    Chain = DAG.getCopyToReg(Chain, dl, Reg, N, InGlue);
    InGlue = Chain.getValue(1);
  }

  // If the callee is a GlobalAddress node (quite common, every direct call is)
  // turn it into a TargetGlobalAddress node so that legalize doesn't hack it.
  // Likewise ExternalSymbol -> TargetExternalSymbol.
  // The callee is an iPTR (i32) symbol; jsr narrows it to a 16-bit code address
  // at print time (code is resident, never paged).
  //
  if (GlobalAddressSDNode *G = dyn_cast<GlobalAddressSDNode>(Callee))
    Callee = DAG.getTargetGlobalAddress(G->getGlobal(), dl, MVT::i32);
  else if (ExternalSymbolSDNode *E = dyn_cast<ExternalSymbolSDNode>(Callee))
    Callee = DAG.getTargetExternalSymbol(E->getSymbol(), MVT::i32);

  // Returns a chain & a flag for retval copy to use.
  SDVTList NodeTys = DAG.getVTList(MVT::Other, MVT::Glue);
  SmallVector<SDValue, 8> Ops;
  Ops.push_back(Chain);
  Ops.push_back(Callee);

  // Add argument registers to the end of the list so that they are
  // known live into the call.
  for (const auto &[Reg, N] : RegsToPass)
    Ops.push_back(DAG.getRegister(Reg, N.getValueType()));

  // The call clobbers the caller-saved registers -- crucially the caller-saved
  // half of the shared imaginary register file (R0..R15), which the callee
  // reuses as its own DP register file. The mask tells the allocator to keep
  // values live across the call only in callee-saved registers (or spill).
  const TargetRegisterInfo *TRI =
      DAG.getMachineFunction().getSubtarget().getRegisterInfo();
  const uint32_t *Mask =
      TRI->getCallPreservedMask(DAG.getMachineFunction(), CallConv);
  assert(Mask && "Missing call preserved mask for calling convention");
  Ops.push_back(DAG.getRegisterMask(Mask));

  if (InGlue.getNode())
    Ops.push_back(InGlue);

  Chain = DAG.getNode(FR6809ISD::CALL, dl, NodeTys, Ops);
  InGlue = Chain.getValue(1);

  // Create the CALLSEQ_END node.
  Chain = DAG.getCALLSEQ_END(Chain, NumBytes, 0, InGlue, dl);
  InGlue = Chain.getValue(1);

  // Handle result values, copying them out of physregs into vregs that we
  // return.
  return LowerCallResult(Chain, InGlue, CallConv, isVarArg, Ins, dl,
                         DAG, InVals);
}

/// LowerCallResult - Lower the result values of a call into the
/// appropriate copies out of appropriate physical registers.
///
SDValue FR6809TargetLowering::LowerCallResult(
    SDValue Chain, SDValue InGlue, CallingConv::ID CallConv, bool isVarArg,
    const SmallVectorImpl<ISD::InputArg> &Ins, const SDLoc &dl,
    SelectionDAG &DAG, SmallVectorImpl<SDValue> &InVals) const {

  // Assign locations to each value returned by this call.
  SmallVector<CCValAssign, 16> RVLocs;
  CCState CCInfo(CallConv, isVarArg, DAG.getMachineFunction(), RVLocs,
                 *DAG.getContext());

  AnalyzeReturnValues(CCInfo, RVLocs, Ins);

  // Copy all of the result registers out of their specified physreg.
  for (unsigned i = 0; i != RVLocs.size(); ++i) {
    Chain = DAG.getCopyFromReg(Chain, dl, RVLocs[i].getLocReg(),
                               RVLocs[i].getValVT(), InGlue).getValue(1);
    InGlue = Chain.getValue(2);
    InVals.push_back(Chain.getValue(0));
  }

  return Chain;
}

SDValue FR6809TargetLowering::LowerShifts(SDValue Op,
                                          SelectionDAG &DAG) const {
  unsigned Opc = Op.getOpcode();
  SDNode* N = Op.getNode();
  EVT VT = Op.getValueType();
  SDLoc dl(N);

  // Expand non-constant shifts to loops:
  if (!isa<ConstantSDNode>(N->getOperand(1)))
    return Op;

  uint64_t ShiftAmount = N->getConstantOperandVal(1);

  // A very large constant shift on the widest type (i128) would unroll into one
  // single-step template per bit -- only worth routing to the variable-count
  // loop pseudo there. For i32/i64 always unroll: looping them splits the basic
  // block mid-function and perturbed register allocation of a surrounding loop
  // (it corrupted a vertex in the FP16 wireframe demo via ms32's i32 shifts).
  // The original compile-time blowups (i128 ctlz/popcount/mulo) are handled by
  // libcalls now, so they no longer reach this inline path.
  unsigned Bytes = VT.getScalarSizeInBits() / 8;

  // i64 >> 32 or more: the high half, shifted as an i32 and extended (2026-12-21).
  if (VT == MVT::i64 && Opc != ISD::SHL && ShiftAmount >= 32 && ShiftAmount < 64) {
    SDValue Hi = DAG.getTargetExtractSubreg(llvm::sub_dword_hi, dl, MVT::i32, N->getOperand(0));
    if (ShiftAmount > 32)
      Hi = DAG.getNode(Opc, dl, MVT::i32, Hi, DAG.getConstant(ShiftAmount - 32, dl, N->getOperand(1).getValueType()));
    return DAG.getNode(Opc == ISD::SRL ? ISD::ZERO_EXTEND : ISD::SIGN_EXTEND, dl, VT, Hi);
  }

  // i32 whose high word is (and stays) zero: shift the low word (2026-12-21, `table16[byte]`).
  if (VT == MVT::i32 && Opc != ISD::SRA && ShiftAmount > 0 && ShiftAmount < 16) {
    unsigned LZ = DAG.computeKnownBits(N->getOperand(0)).countMinLeadingZeros();
    if (LZ >= 16 + (Opc == ISD::SHL ? ShiftAmount : 0)) {
      SDValue Lo = DAG.getNode(ISD::TRUNCATE, dl, MVT::i16, N->getOperand(0));
      Lo = DAG.getNode(Opc, dl, MVT::i16, Lo, DAG.getConstant(ShiftAmount, dl, N->getOperand(1).getValueType()));
      return DAG.getNode(ISD::ZERO_EXTEND, dl, MVT::i32, Lo);
    }
  }

  // i32 by 17-31: only one word matters, shift that (2026-12-21, `x / 10` on a u16).
  if (VT == MVT::i32 && ShiftAmount > 16 && ShiftAmount < 32 && ShiftAmount % 8) {
    SDValue Amt = DAG.getConstant(ShiftAmount - 16, dl, N->getOperand(1).getValueType());
    if (Opc == ISD::SHL) {
      SDValue Lo = DAG.getNode(ISD::TRUNCATE, dl, MVT::i16, N->getOperand(0));
      Lo = DAG.getNode(ISD::ANY_EXTEND, dl, VT, DAG.getNode(Opc, dl, MVT::i16, Lo, Amt));
      return DAG.getNode(FR6809ISD::BSHL, dl, VT, Lo, DAG.getTargetConstant(2, dl, MVT::i8));
    }
    SDValue Hi = DAG.getTargetExtractSubreg(llvm::sub_word_hi, dl, MVT::i16, N->getOperand(0));
    return DAG.getNode(Opc == ISD::SRL ? ISD::ZERO_EXTEND : ISD::SIGN_EXTEND, dl, VT,
                       DAG.getNode(Opc, dl, MVT::i16, Hi, Amt));
  }

  // Whole bytes first (2026-11-21): a shift by 8k+r is k bytes moved in the DP
  // (FR6809ISD::BSHL/BSRL/BSRA -> byte / word copies + a zero or sign fill)
  // and then r <= 7 single steps. Before this a shift by 32 on an i64 was 32
  // full-width single-bit templates (hundreds of instructions).
  SDValue Victim = N->getOperand(0);
  if (ShiftAmount >= 8 && Bytes >= 2) {
    unsigned K = std::min<uint64_t>(ShiftAmount / 8, Bytes);
    unsigned BOpc = Opc == ISD::SHL ? FR6809ISD::BSHL
                  : Opc == ISD::SRL ? FR6809ISD::BSRL
                                    : FR6809ISD::BSRA;
    Victim = DAG.getNode(BOpc, dl, VT, Victim,
                         DAG.getTargetConstant(K, dl, MVT::i8));
    ShiftAmount = (K == Bytes) ? 0 : ShiftAmount % 8;
  }
  if (ShiftAmount > 8 && Bytes >= 16)
    return Op;

  // Expand a constant-count shift into a chain of single-step shifts. Each step
  // selects to a real 6809 direct-page VM template (RLA = asl/rol left, RRCL =
  // lsr/ror logical right, RRA = asr/ror arithmetic right). Speed is a non-goal,
  // so even a shift by 15 is just 15 in-place byte shifts -- no MSP430 swpb or
  // hardware-multiplier tricks.
  // i16 by 1-7: one node, done in D (2026-12-18). See FR6809shlk in FR6809InstrInfo.td.
  // i32 likewise, one word in D (2026-12-19).
  if ((VT == MVT::i16 || VT == MVT::i32 || VT == MVT::i64) && ShiftAmount >= 1 && ShiftAmount <= 7) {
    unsigned KOpc = Opc == ISD::SHL ? FR6809ISD::SHLK
                  : Opc == ISD::SRL ? FR6809ISD::SRLK
                                    : FR6809ISD::SRAK;
    return DAG.getNode(KOpc, dl, VT, Victim,
                       DAG.getTargetConstant(ShiftAmount, dl, MVT::i8));
  }
  unsigned ShiftNode = Opc == ISD::SHL ? FR6809ISD::RLA
                     : Opc == ISD::SRL ? FR6809ISD::RRCL    // logical right
                                       : FR6809ISD::RRA;    // arithmetic right
  while (ShiftAmount--)
    Victim = DAG.getNode(ShiftNode, dl, VT, Victim);

  return Victim;
}

// (x >> k) & m with m <= 255, and (i8 / i16 / i32) (x >> k): pick the byte or two that matter instead of shifting the
// whole value (2026-12-21, the operand fields of Lua's instructions: 40 instructions -> 7).
SDValue FR6809TargetLowering::LowerBitField(SDValue Op, SelectionDAG &DAG) const {
  SDLoc DL(Op);
  EVT VT = Op.getValueType();
  bool Trunc = Op.getOpcode() == ISD::TRUNCATE;
  SDValue X = Op.getOperand(0);
  uint64_t Mask = 0xFF;
  if (!Trunc) {
    auto *C = dyn_cast<ConstantSDNode>(Op.getOperand(1));
    if (!C || C->getAPIntValue().ugt(0xFF) || C->isZero())
      return Op;
    Mask = C->getZExtValue();
  }
  while ((!Trunc || VT == MVT::i8) && X.getOpcode() == ISD::TRUNCATE)
    X = X.getOperand(0);                            // only its low 8 bits are asked for
  unsigned K = 0;
  if ((X.getOpcode() == ISD::SRL || X.getOpcode() == ISD::SRA) && isa<ConstantSDNode>(X.getOperand(1))) {
    unsigned XBits = X.getValueType().getScalarSizeInBits();
    uint64_t Sh = X.getConstantOperandVal(1);
    unsigned Want = Trunc ? VT.getScalarSizeInBits() : 8;
    if (Sh >= XBits || (X.getOpcode() == ISD::SRA && Sh + Want > XBits))
      return Op;
    K = Sh;
    if (Trunc && VT == MVT::i32) {
      if (X.getValueType() != MVT::i64 || K < 32)
        return Op;
      SDValue Hi = DAG.getTargetExtractSubreg(llvm::sub_dword_hi, DL, MVT::i32, X.getOperand(0));
      return K == 32 ? Hi : DAG.getNode(X.getOpcode(), DL, MVT::i32, Hi, DAG.getConstant(K - 32, DL, X.getOperand(1).getValueType()));
    }
    X = X.getOperand(0);
  } else if (Trunc)
    return Op;
  EVT XT = X.getValueType();
  if (XT != MVT::i16 && XT != MVT::i32 && XT != MVT::i64)
    return Op;
  unsigned N = XT.getScalarSizeInBits() / 8, B = K / 8, R = K % 8;
  SDValue V;
  if (Trunc && VT == MVT::i16) {
    // Left by 8 - R and the word one byte further up, instead of right by K (`a * b >> 14` in fixed point, 2026-12-31).
    if (R >= 4 && B + 3 <= N && XT == MVT::i32)
      return DAG.getNode(FR6809ISD::WEX, DL, MVT::i16,
                         DAG.getNode(ISD::SHL, DL, XT, X, DAG.getConstant(8 - R, DL, MVT::i8)),
                         DAG.getTargetConstant(N - 3 - B, DL, MVT::i32));
    if (R || B + 2 > N)
      return Op;
    return DAG.getNode(FR6809ISD::WEX, DL, MVT::i16, X, DAG.getTargetConstant(N - 2 - B, DL, MVT::i32));
  }
  bool One = R + llvm::bit_width(Mask) <= 8 || B + 1 >= N;
  if (One && Mask >= (0xFFu >> R))
    Mask = 0xFF;                                    // the shift has cleared the rest
  V = DAG.getNode(One ? FR6809ISD::BFXB : FR6809ISD::BFXW, DL, MVT::i16, X,
                  DAG.getTargetConstant(One ? N - 1 - B : N - 2 - B, DL, MVT::i32), DAG.getTargetConstant(R, DL, MVT::i8),
                  DAG.getTargetConstant(Mask, DL, MVT::i16));
  return VT == MVT::i16 ? V : DAG.getNode(VT == MVT::i8 ? ISD::TRUNCATE : ISD::ZERO_EXTEND, DL, VT, V);
}

// A product of small values with the 8x8 mul instead of __mulhi3 / __mulsi3 (2026-12-21: an index times the size of
// a structure). Nothing returned = the library call.
SDValue FR6809TargetLowering::LowerMUL(SDValue Op, SelectionDAG &DAG) const {
  SDLoc DL(Op);
  EVT VT = Op.getValueType();
  SDValue A = Op.getOperand(0), B = Op.getOperand(1);
  auto Bits = [&](SDValue V) { return DAG.computeKnownBits(V).countMaxActiveBits(); };
  auto I16 = [&](SDValue V) { return DAG.getZExtOrTrunc(V, DL, MVT::i16); };
  // Two 16-bit values extended to 32: __mulhisi3 / __umulhisi3 take them as they are (2026-12-31; it was __mulsi3 with
  // both extended first).
  auto Mul16 = [&]() -> SDValue {
    if (VT != MVT::i32)
      return SDValue();
    bool U = Bits(A) <= 16 && Bits(B) <= 16;
    if (!U && (DAG.ComputeNumSignBits(A) < 17 || DAG.ComputeNumSignBits(B) < 17))
      return SDValue();
    TargetLowering::ArgListTy Args;
    for (SDValue V : {A, B})
      Args.emplace_back(DAG.getNode(ISD::TRUNCATE, DL, MVT::i16, V), Type::getInt16Ty(*DAG.getContext()));
    TargetLowering::CallLoweringInfo CLI(DAG);
    CLI.setDebugLoc(DL).setChain(DAG.getEntryNode()).setLibCallee(CallingConv::C, Type::getInt32Ty(*DAG.getContext()),
        DAG.getExternalSymbol(U ? "__umulhisi3" : "__mulhisi3", getPointerTy(DAG.getDataLayout())), std::move(Args));
    return LowerCallTo(CLI).first;
  };
  unsigned BA = Bits(A);
  if (auto *C = dyn_cast<ConstantSDNode>(B)) {
    if (C->getAPIntValue().ugt(255))
      return Mul16();
    SDValue K = DAG.getTargetConstant(C->getZExtValue(), DL, MVT::i16);
    if (BA <= 8)
      return DAG.getZExtOrTrunc(DAG.getNode(FR6809ISD::MULKB, DL, MVT::i16, I16(A), K), DL, VT);
    if (VT == MVT::i32 && BA <= 16)
      return DAG.getNode(FR6809ISD::MULKU, DL, VT, I16(A), K);
    if (VT == MVT::i32 && DAG.shouldOptForSize())
      return SDValue();
    return DAG.getNode(FR6809ISD::MULKL, DL, VT, A, K);
  }
  if (BA <= 8 && Bits(B) <= 8)
    return DAG.getZExtOrTrunc(DAG.getNode(FR6809ISD::MULBB, DL, MVT::i16, I16(A), I16(B)), DL, VT);
  return Mul16();
}

// Count leading zeros / population count on a wide integer. The generic Expand
// emits a long shift/or/add bit-twiddle, and our constant wide shifts unroll one
// single-step template per bit -- so CTLZ/CTPOP on i64/i128 expanded to tens of
// thousands of instructions and minutes of compile time. Emit a libgcc call
// (__clz{si,di,ti}2 / __popcount{si,di,ti}2) instead: one jsr, like mul/div.
// libgcc's count helpers return C `int`, which is 16-bit here, so the i16 result
// is zero-extended back to the node's (wide) result type. CTTZ has no libgcc
// entry, but core only uses cttz on i32 and that expands cheaply via CTPOP.
SDValue FR6809TargetLowering::LowerCountOp(SDValue Op, SelectionDAG &DAG) const {
  SDLoc dl(Op);
  EVT VT = Op.getValueType();
  unsigned Opc = Op.getOpcode();
  bool IsPop = Opc == ISD::CTPOP;

  RTLIB::Libcall LC;
  switch (VT.getSimpleVT().SimpleTy) {
  default: llvm_unreachable("unexpected type for CTLZ/CTPOP libcall");
  case MVT::i32:  LC = IsPop ? RTLIB::CTPOP_I32  : RTLIB::CTLZ_I32;  break;
  case MVT::i64:  LC = IsPop ? RTLIB::CTPOP_I64  : RTLIB::CTLZ_I64;  break;
  case MVT::i128: LC = IsPop ? RTLIB::CTPOP_I128 : RTLIB::CTLZ_I128; break;
  }

  MakeLibCallOptions CallOptions;
  // The helper returns C int (i16 on this target); the count (0..128) fits.
  std::pair<SDValue, SDValue> Call =
      makeLibCall(DAG, LC, MVT::i16, Op.getOperand(0), CallOptions, dl);
  // Zero-extend the i16 count to the node's (wide) result type. The wide zext
  // patterns (i16->i64/i128, i32->i128) compose the ZEXTvm templates.
  return DAG.getNode(ISD::ZERO_EXTEND, dl, VT, Call.first);
}

// Overflow-checked i128 multiply. The generic expansion widens to (illegal)
// i256 and falls back to forceExpandWideMUL -- a huge DAG and minutes of compile
// time. Instead lower here so every sub-operation stays on a legal/bounded type:
//   UMULO -> the standard i64-half schoolbook (each i64 UMULO widens to legal
//            i128 = one __multi3; the >>64 shifts are runtime loops).
//   SMULO -> the __muloti4 libcall (returns the product, writes overflow via a
//            pointer arg), mirroring the integer type-legalizer.
SDValue FR6809TargetLowering::LowerXMULO(SDValue Op, SelectionDAG &DAG) const {
  SDLoc dl(Op);
  EVT VT = Op.getValueType();                 // i128
  EVT BitVT = Op.getValue(1).getValueType();  // overflow result type
  SDValue LHS = Op.getOperand(0), RHS = Op.getOperand(1);

  if (Op.getOpcode() == ISD::UMULO) {
    // product = a * b   (__multi3, one libcall)
    // overflow iff b != 0 && product u/ b != a   (the classic division check;
    // __udivti3, one libcall). Both are single nodes, so this compiles in
    // constant time -- unlike the generic i256-widening expansion. The unused
    // divide when b == 0 is masked out (and the soft divide does not trap).
    SDValue Prod = DAG.getNode(ISD::MUL, dl, VT, LHS, RHS);
    SDValue Zero = DAG.getConstant(0, dl, VT);
    SDValue BNonZero = DAG.getSetCC(dl, BitVT, RHS, Zero, ISD::SETNE);
    SDValue Quot = DAG.getNode(ISD::UDIV, dl, VT, Prod, RHS);
    SDValue Mismatch = DAG.getSetCC(dl, BitVT, Quot, LHS, ISD::SETNE);
    SDValue Ovf = DAG.getNode(ISD::AND, dl, BitVT, BNonZero, Mismatch);
    return DAG.getMergeValues({Prod, Ovf}, dl);
  }

  // SMULO: __muloti4(a, b, int *overflow) -> product; *overflow set on overflow.
  EVT PtrVT = getPointerTy(DAG.getDataLayout());
  Type *RetTy = VT.getTypeForEVT(*DAG.getContext());
  // The helper writes a C `int` (16-bit here) through the pointer.
  SDValue OvfSlot = DAG.CreateStackTemporary(MVT::i16);
  SDValue Chain = DAG.getStore(DAG.getEntryNode(), dl,
                               DAG.getConstant(0, dl, MVT::i16), OvfSlot,
                               MachinePointerInfo());

  TargetLowering::ArgListTy Args;
  for (SDValue V : {LHS, RHS}) {
    TargetLowering::ArgListEntry E(V, VT.getTypeForEVT(*DAG.getContext()));
    E.IsSExt = true;
    Args.push_back(E);
  }
  TargetLowering::ArgListEntry PtrArg(
      OvfSlot, PointerType::getUnqual(*DAG.getContext()));
  Args.push_back(PtrArg);

  SDValue Callee = DAG.getExternalSymbol(getLibcallImpl(RTLIB::MULO_I128), PtrVT);
  TargetLowering::CallLoweringInfo CLI(DAG);
  CLI.setDebugLoc(dl).setChain(Chain).setLibCallee(
      CallingConv::C, RetTy, Callee, std::move(Args));
  std::pair<SDValue, SDValue> CallInfo = LowerCallTo(CLI);

  SDValue Ovf16 = DAG.getLoad(MVT::i16, dl, CallInfo.second, OvfSlot,
                              MachinePointerInfo());
  SDValue Ovf = DAG.getSetCC(dl, BitVT, Ovf16,
                             DAG.getConstant(0, dl, MVT::i16), ISD::SETNE);
  return DAG.getMergeValues({CallInfo.first, Ovf}, dl);
}

// Combined quotient+remainder. Lower to a single divide (libcall) plus
// rem = a - (a/b)*b (one __multi3 + a subtract); a/b * b never overflows since
// the quotient times the divisor is at most a, so the low 128 bits are exact.
// Emitting a MUL (not a second UREM) keeps the DAG combiner from re-forming
// DIVREM and looping.
SDValue FR6809TargetLowering::LowerDIVREM(SDValue Op, SelectionDAG &DAG) const {
  SDLoc dl(Op);
  EVT VT = Op.getValueType();
  bool isSigned = Op.getOpcode() == ISD::SDIVREM;
  SDValue A = Op.getOperand(0), B = Op.getOperand(1);
  SDValue Div = DAG.getNode(isSigned ? ISD::SDIV : ISD::UDIV, dl, VT, A, B);
  SDValue Rem = DAG.getNode(ISD::SUB, dl, VT, A,
                            DAG.getNode(ISD::MUL, dl, VT, Div, B));
  return DAG.getMergeValues({Div, Rem}, dl);
}

SDValue FR6809TargetLowering::LowerGlobalAddress(SDValue Op,
                                                 SelectionDAG &DAG) const {
  const GlobalValue *GV = cast<GlobalAddressSDNode>(Op)->getGlobal();
  int64_t Offset = cast<GlobalAddressSDNode>(Op)->getOffset();
  EVT PtrVT = Op.getValueType();

  // doremi-kintex: a variable whose symbol is __near_XXX (extern T v __asm__("__near_100");) lives at $XXX of this
  // CPU's own BRAM = physical $0FFF2XXX, logical page 0. It is just that constant address, so FR6809WindowReuse
  // turns the accesses into plain `ldd $0100` (2026-12-19, DOOM's global variables).
  StringRef Name = GV->getName();
  Name.consume_front("\x01");
  unsigned Near;
  if (Name.consume_front("__near_") && !Name.getAsInteger(16, Near) && Near < 0x1000)
    return DAG.getConstant(0x0FFF2000 + Near + Offset, SDLoc(Op), PtrVT);

  // An offset that takes the sum below 0 or past 28 bits (`a[n - 100000]`) cannot be sliced by the assembler
  // (`/65536` rounds towards 0): add it at run time (2026-12-20, gcc.c-torture index-1).
  if (Offset < -0x1000 || Offset > 0x07FFFFFF)
    return DAG.getNode(ISD::ADD, SDLoc(Op), PtrVT, LowerGlobalAddress(DAG.getGlobalAddress(GV, SDLoc(Op), PtrVT), DAG),
                       DAG.getSignedConstant(Offset, SDLoc(Op), PtrVT));

  // Create the TargetGlobalAddress node, folding in the constant offset.
  SDValue Result = DAG.getTargetGlobalAddress(GV, SDLoc(Op), PtrVT, Offset);
  return DAG.getNode(FR6809ISD::Wrapper, SDLoc(Op), PtrVT, Result);
}

SDValue FR6809TargetLowering::LowerExternalSymbol(SDValue Op,
                                                  SelectionDAG &DAG) const {
  SDLoc dl(Op);
  const char *Sym = cast<ExternalSymbolSDNode>(Op)->getSymbol();
  EVT PtrVT = Op.getValueType();
  SDValue Result = DAG.getTargetExternalSymbol(Sym, PtrVT);

  return DAG.getNode(FR6809ISD::Wrapper, dl, PtrVT, Result);
}

SDValue FR6809TargetLowering::LowerBlockAddress(SDValue Op,
                                                SelectionDAG &DAG) const {
  SDLoc dl(Op);
  const BlockAddress *BA = cast<BlockAddressSDNode>(Op)->getBlockAddress();
  EVT PtrVT = Op.getValueType();
  SDValue Result = DAG.getTargetBlockAddress(BA, PtrVT);

  return DAG.getNode(FR6809ISD::Wrapper, dl, PtrVT, Result);
}

static SDValue EmitCMP(SDValue &LHS, SDValue &RHS, SDValue &TargetCC,
                       ISD::CondCode CC, const SDLoc &dl, SelectionDAG &DAG) {
  // FIXME: Handle bittests someday
  assert(!LHS.getValueType().isFloatingPoint() && "We don't handle FP yet");

  // The constant of a comparison to be turned into one with constant + 1; not the largest value, where that wraps
  // round (`x <= INT_MAX` became `x < INT_MIN`; only seen at -O0, where nothing folds it before. 2026-12-20).
  auto CanAddOne = [](SDValue V, bool Signed) -> const ConstantSDNode * {
    auto *C = dyn_cast<ConstantSDNode>(V);
    return C && !(Signed ? C->isMaxSignedValue() : C->isAllOnes()) ? C : nullptr;
  };

  // FIXME: Handle jump negative someday
  FR6809CC::CondCodes TCC = FR6809CC::COND_INVALID;
  switch (CC) {
  default: llvm_unreachable("Invalid integer condition!");
  case ISD::SETEQ:
    TCC = FR6809CC::COND_E;     // aka COND_Z
    // Minor optimization: if LHS is a constant, swap operands, then the
    // constant can be folded into comparison.
    if (LHS.getOpcode() == ISD::Constant)
      std::swap(LHS, RHS);
    break;
  case ISD::SETNE:
    TCC = FR6809CC::COND_NE;    // aka COND_NZ
    // Minor optimization: if LHS is a constant, swap operands, then the
    // constant can be folded into comparison.
    if (LHS.getOpcode() == ISD::Constant)
      std::swap(LHS, RHS);
    break;
  case ISD::SETULE:
    std::swap(LHS, RHS);
    [[fallthrough]];
  case ISD::SETUGE:
    // Turn lhs u>= rhs with lhs constant into rhs u< lhs+1, this allows us to
    // fold constant into instruction.
    if (const ConstantSDNode *C = CanAddOne(LHS, /*Signed=*/false)) {
      LHS = RHS;
      RHS =
          DAG.getSignedConstant(C->getSExtValue() + 1, dl, C->getValueType(0));
      TCC = FR6809CC::COND_LO;
      break;
    }
    TCC = FR6809CC::COND_HS;    // aka COND_C
    break;
  case ISD::SETUGT:
    std::swap(LHS, RHS);
    [[fallthrough]];
  case ISD::SETULT:
    // Turn lhs u< rhs with lhs constant into rhs u>= lhs+1, this allows us to
    // fold constant into instruction.
    if (const ConstantSDNode *C = CanAddOne(LHS, /*Signed=*/false)) {
      LHS = RHS;
      RHS =
          DAG.getSignedConstant(C->getSExtValue() + 1, dl, C->getValueType(0));
      TCC = FR6809CC::COND_HS;
      break;
    }
    TCC = FR6809CC::COND_LO;    // aka COND_NC
    break;
  case ISD::SETLE:
    std::swap(LHS, RHS);
    [[fallthrough]];
  case ISD::SETGE:
    // Turn lhs >= rhs with lhs constant into rhs < lhs+1, this allows us to
    // fold constant into instruction.
    if (const ConstantSDNode *C = CanAddOne(LHS, /*Signed=*/true)) {
      LHS = RHS;
      RHS =
          DAG.getSignedConstant(C->getSExtValue() + 1, dl, C->getValueType(0));
      TCC = FR6809CC::COND_L;
      break;
    }
    TCC = FR6809CC::COND_GE;
    break;
  case ISD::SETGT:
    std::swap(LHS, RHS);
    [[fallthrough]];
  case ISD::SETLT:
    // Turn lhs < rhs with lhs constant into rhs >= lhs+1, this allows us to
    // fold constant into instruction.
    if (const ConstantSDNode *C = CanAddOne(LHS, /*Signed=*/true)) {
      LHS = RHS;
      RHS =
          DAG.getSignedConstant(C->getSExtValue() + 1, dl, C->getValueType(0));
      TCC = FR6809CC::COND_GE;
      break;
    }
    TCC = FR6809CC::COND_L;
    break;
  }

  TargetCC = DAG.getConstant(TCC, dl, MVT::i8);
  return DAG.getNode(FR6809ISD::CMP, dl, MVT::Glue, LHS, RHS);
}


// The flags of an i32 compare: a different template for == / != (Z of all 32 bits) and for the orderings (C, N^V).
static SDValue EmitFlag(SDValue Flag, SDValue LHS, SDValue RHS, SDValue TargetCC,
                        const SDLoc &DL, SelectionDAG &DAG) {
  if (LHS.getValueType() == MVT::i64)
    return DAG.getNode(FR6809ISD::CMP64, DL, MVT::Glue, LHS, RHS);
  if (LHS.getValueType() != MVT::i32)
    return Flag;
  unsigned CC = TargetCC->getAsZExtVal();
  bool Z = CC == FR6809CC::COND_E || CC == FR6809CC::COND_NE;
  return DAG.getNode(Z ? FR6809ISD::CMP32Z : FR6809ISD::CMP32, DL, MVT::Glue, LHS, RHS);
}

// An i64 == / != is an i32 test: ((ahi ^ bhi) | (alo ^ blo)) against 0; the sign alone is in the high half. The other
// orderings stay i64 (CMP64 / CMPBR64: one subtraction with borrow, 2026-12-21; they used to be three compares joined
// with and / or).
bool FR6809TargetLowering::rewriteI64Compare(SDValue &LHS, SDValue &RHS,
                                             ISD::CondCode &CC, const SDLoc &DL,
                                             SelectionDAG &DAG) const {
  if (LHS.getValueType() != MVT::i64)
    return false;
  auto Half = [&](SDValue V, bool Hi) {
    if (auto *C = dyn_cast<ConstantSDNode>(V))
      return DAG.getConstant(C->getAPIntValue().extractBits(32, Hi ? 32 : 0), DL, MVT::i32);
    return DAG.getTargetExtractSubreg(Hi ? llvm::sub_dword_hi : llvm::sub_dword_lo, DL, MVT::i32, V);
  };
  if (CC == ISD::SETEQ || CC == ISD::SETNE) {
    SDValue Hi = DAG.getNode(ISD::XOR, DL, MVT::i32, Half(LHS, true), Half(RHS, true));
    SDValue Lo = DAG.getNode(ISD::XOR, DL, MVT::i32, Half(LHS, false), Half(RHS, false));
    LHS = DAG.getNode(ISD::OR, DL, MVT::i32, Hi, Lo);
    RHS = DAG.getConstant(0, DL, MVT::i32);
    return true;
  }
  auto *C = dyn_cast<ConstantSDNode>(RHS);
  if (C && ((C->isZero() && (CC == ISD::SETLT || CC == ISD::SETGE)) || (C->isAllOnes() && (CC == ISD::SETGT || CC == ISD::SETLE)))) {
    CC = CC == ISD::SETLT || CC == ISD::SETLE ? ISD::SETLT : ISD::SETGE;
    LHS = Half(LHS, true);
    RHS = DAG.getConstant(0, DL, MVT::i32);
  }
  return true;
}

// i128 compare: split into hi/lo i64 tests (the i64 SETCCs lower in turn via
// the i64 machinery). Same shape as combineI64SetCC, one level up.
SDValue FR6809TargetLowering::combineI128SetCC(SDValue A, SDValue B,
                                               ISD::CondCode CC, const SDLoc &DL,
                                               SelectionDAG &DAG) const {
  SDValue AHi = DAG.getTargetExtractSubreg(llvm::sub_qword_hi, DL, MVT::i64, A);
  SDValue ALo = DAG.getTargetExtractSubreg(llvm::sub_qword_lo, DL, MVT::i64, A);
  SDValue BHi = DAG.getTargetExtractSubreg(llvm::sub_qword_hi, DL, MVT::i64, B);
  SDValue BLo = DAG.getTargetExtractSubreg(llvm::sub_qword_lo, DL, MVT::i64, B);

  auto SetCC = [&](SDValue X, SDValue Y, ISD::CondCode C) {
    return DAG.getSetCC(DL, MVT::i16, X, Y, C);
  };

  if (CC == ISD::SETEQ)
    return DAG.getNode(ISD::AND, DL, MVT::i16, SetCC(ALo, BLo, ISD::SETEQ),
                       SetCC(AHi, BHi, ISD::SETEQ));
  if (CC == ISD::SETNE)
    return DAG.getNode(ISD::OR, DL, MVT::i16, SetCC(ALo, BLo, ISD::SETNE),
                       SetCC(AHi, BHi, ISD::SETNE));

  ISD::CondCode HiStrict, LoUnsigned;
  switch (CC) {
  case ISD::SETLT:  HiStrict = ISD::SETLT;  LoUnsigned = ISD::SETULT; break;
  case ISD::SETLE:  HiStrict = ISD::SETLT;  LoUnsigned = ISD::SETULE; break;
  case ISD::SETGT:  HiStrict = ISD::SETGT;  LoUnsigned = ISD::SETUGT; break;
  case ISD::SETGE:  HiStrict = ISD::SETGT;  LoUnsigned = ISD::SETUGE; break;
  case ISD::SETULT: HiStrict = ISD::SETULT; LoUnsigned = ISD::SETULT; break;
  case ISD::SETULE: HiStrict = ISD::SETULT; LoUnsigned = ISD::SETULE; break;
  case ISD::SETUGT: HiStrict = ISD::SETUGT; LoUnsigned = ISD::SETUGT; break;
  case ISD::SETUGE: HiStrict = ISD::SETUGT; LoUnsigned = ISD::SETUGE; break;
  default: llvm_unreachable("unexpected i128 condition code");
  }
  SDValue HiCC = SetCC(AHi, BHi, HiStrict);
  // Compute the high-half equality from (AHi ^ BHi) == 0, NOT a second
  // SetCC(AHi, BHi, EQ): two SETCCs on the same operands CSE to one cmp, and the
  // Convert path materialises each by copying CC to a register (tfr cc,b; clra;
  // std ...), which clobbers CC between the two reads -- so the second saw
  // garbage. Comparing the XOR against zero is a distinct compare, so each CC
  // capture stands on its own.
  SDValue HiXor = DAG.getNode(ISD::XOR, DL, AHi.getValueType(), AHi, BHi);
  SDValue HiEq = SetCC(HiXor, DAG.getConstant(0, DL, AHi.getValueType()),
                       ISD::SETEQ);
  SDValue LoCC = SetCC(ALo, BLo, LoUnsigned);
  return DAG.getNode(ISD::OR, DL, MVT::i16, HiCC,
                     DAG.getNode(ISD::AND, DL, MVT::i16, HiEq, LoCC));
}

bool FR6809TargetLowering::rewriteI128Compare(SDValue &LHS, SDValue &RHS,
                                              ISD::CondCode &CC, const SDLoc &DL,
                                              SelectionDAG &DAG) const {
  if (LHS.getValueType() != MVT::i128)
    return false;
  LHS = combineI128SetCC(LHS, RHS, CC, DL, DAG);
  RHS = DAG.getConstant(0, DL, MVT::i16);
  CC = ISD::SETNE;
  return true;
}

// Materialise an i128 constant as a BUILD_PAIR of its low/high 64-bit halves
// (each an i64 constant the i64 path materialises). Only i128 ISD::Constant is
// marked Custom, so anything else is left untouched.
SDValue FR6809TargetLowering::LowerConstantI128(SDValue Op,
                                                SelectionDAG &DAG) const {
  if (Op.getValueType() != MVT::i128)
    return Op;
  const APInt &V = cast<ConstantSDNode>(Op)->getAPIntValue();
  SDLoc dl(Op);
  SDValue Lo = DAG.getConstant(V.extractBits(64, 0), dl, MVT::i64);
  SDValue Hi = DAG.getConstant(V.extractBits(64, 64), dl, MVT::i64);
  // Use the target BUILDPAIR128 node (not ISD::BUILD_PAIR): the generic node
  // would be folded back into an i128 Constant and loop with this Custom path.
  return DAG.getNode(FR6809ISD::BUILDPAIR128, dl, MVT::i128, Lo, Hi);
}

SDValue FR6809TargetLowering::LowerBR_CC(SDValue Op, SelectionDAG &DAG) const {
  SDValue Chain = Op.getOperand(0);
  ISD::CondCode CC = cast<CondCodeSDNode>(Op.getOperand(1))->get();
  SDValue LHS   = Op.getOperand(2);
  SDValue RHS   = Op.getOperand(3);
  SDValue Dest  = Op.getOperand(4);
  SDLoc dl  (Op);

  rewriteI128Compare(LHS, RHS, CC, dl, DAG);
  rewriteI64Compare(LHS, RHS, CC, dl, DAG);
  rewriteF16Compare(LHS, RHS, CC, dl, DAG);

  // Lower straight to the fused compare+branch node (FR6809ISD::CMPBR) rather
  // than separate glued CMP + BR_CC nodes. The old glued form collapses to two
  // independent MachineInstrs right after isel (SelectionDAG glue does not
  // survive past instruction selection), leaving nothing to stop later
  // passes -- specifically post-RA spill-code insertion -- from placing a
  // CC-clobbering reload between the compare and the branch that reads its
  // result. See FR6809InstrInfo.td's SDT_FR6809CmpBr comment; this was a real,
  // reproduced miscompile (confirmed in the post-regalloc MIR: a MOV32rm
  // spill reload, itself declaring implicit-def $cc, sitting directly between
  // a CMPvm8i and the JCC depending on it). CMPBR16/16i/8/8i stay one
  // MachineInstr through register allocation and only split into the real
  // compare+branch pair in expandPostRAPseudo, once RA is completely done.
  SDValue TargetCC;
  EmitCMP(LHS, RHS, TargetCC, CC, dl, DAG); // side effect: fills TargetCC,
                                            // may swap/adjust LHS/RHS; its own
                                            // FR6809ISD::CMP node is unused
                                            // and left for the DAG to prune.

  return DAG.getNode(FR6809ISD::CMPBR, dl, MVT::Other,
                     Chain, LHS, RHS, TargetCC, Dest);
}

SDValue FR6809TargetLowering::LowerSETCC(SDValue Op, SelectionDAG &DAG) const {
  SDValue LHS   = Op.getOperand(0);
  SDValue RHS   = Op.getOperand(1);
  SDLoc dl  (Op);

  // A 128-bit compare decomposes into an i16 boolean directly.
  {
    ISD::CondCode IC = cast<CondCodeSDNode>(Op.getOperand(2))->get();
    if (rewriteI128Compare(LHS, RHS, IC, dl, DAG))
      return DAG.getZExtOrTrunc(LHS, dl, Op.getValueType());
  }


  // A half compare is rewritten to an integer test on the FPU CMP result.
  {
    ISD::CondCode FC = cast<CondCodeSDNode>(Op.getOperand(2))->get();
    if (rewriteF16Compare(LHS, RHS, FC, dl, DAG))
      return DAG.getZExtOrTrunc(
          DAG.getSetCC(dl, MVT::i16, LHS, RHS, FC), dl, Op.getValueType());
  }

  // 1 or 0 by a short branch. (2026-12-19: == / != / u< / u>= used to copy CC into a register and shift / mask / flip
  // the bit, up to 25 instructions; the diamond is 5.)
  ISD::CondCode CC = cast<CondCodeSDNode>(Op.getOperand(2))->get();
  rewriteI64Compare(LHS, RHS, CC, dl, DAG);
  SDValue TargetCC;
  SDValue Flag = EmitCMP(LHS, RHS, TargetCC, CC, dl, DAG);
  Flag = EmitFlag(Flag, LHS, RHS, TargetCC, dl, DAG);
  EVT VT = Op.getValueType();
  SDValue Ops[] = {DAG.getConstant(1, dl, VT), DAG.getConstant(0, dl, VT), TargetCC, Flag};
  return DAG.getNode(FR6809ISD::SELECT_CC, dl, VT, Ops);
}

SDValue FR6809TargetLowering::LowerSELECT_CC(SDValue Op,
                                             SelectionDAG &DAG) const {
  SDValue LHS    = Op.getOperand(0);
  SDValue RHS    = Op.getOperand(1);
  SDValue TrueV  = Op.getOperand(2);
  SDValue FalseV = Op.getOperand(3);
  ISD::CondCode CC = cast<CondCodeSDNode>(Op.getOperand(4))->get();
  SDLoc dl   (Op);

  rewriteI128Compare(LHS, RHS, CC, dl, DAG);
  rewriteI64Compare(LHS, RHS, CC, dl, DAG);
  rewriteF16Compare(LHS, RHS, CC, dl, DAG);

  SDValue TargetCC;
  SDValue Flag = EmitCMP(LHS, RHS, TargetCC, CC, dl, DAG);
  Flag = EmitFlag(Flag, LHS, RHS, TargetCC, dl, DAG);

  SDValue Ops[] = {TrueV, FalseV, TargetCC, Flag};

  return DAG.getNode(FR6809ISD::SELECT_CC, dl, Op.getValueType(), Ops);
}

SDValue FR6809TargetLowering::LowerSIGN_EXTEND(SDValue Op,
                                               SelectionDAG &DAG) const {
  SDValue Val = Op.getOperand(0);
  EVT VT      = Op.getValueType();
  SDLoc dl(Op);

  assert(VT == MVT::i16 && "Only support i16 for now!");

  return DAG.getNode(ISD::SIGN_EXTEND_INREG, dl, VT,
                     DAG.getNode(ISD::ANY_EXTEND, dl, VT, Val),
                     DAG.getValueType(Val.getValueType()));
}

SDValue
FR6809TargetLowering::getReturnAddressFrameIndex(SelectionDAG &DAG) const {
  MachineFunction &MF = DAG.getMachineFunction();
  FR6809MachineFunctionInfo *FuncInfo = MF.getInfo<FR6809MachineFunctionInfo>();
  int ReturnAddrIndex = FuncInfo->getRAIndex();
  MVT PtrVT = getFrameIndexTy(MF.getDataLayout());

  if (ReturnAddrIndex == 0) {
    // Set up a frame object for the return address.
    uint64_t SlotSize = 2;      // jsr pushes the 16-bit logical address
    ReturnAddrIndex = MF.getFrameInfo().CreateFixedObject(SlotSize, -SlotSize,
                                                           true);
    FuncInfo->setRAIndex(ReturnAddrIndex);
  }

  return DAG.getFrameIndex(ReturnAddrIndex, PtrVT);
}

SDValue FR6809TargetLowering::LowerRETURNADDR(SDValue Op,
                                              SelectionDAG &DAG) const {
  MachineFrameInfo &MFI = DAG.getMachineFunction().getFrameInfo();
  MFI.setReturnAddressIsTaken(true);

  unsigned Depth = Op.getConstantOperandVal(0);
  SDLoc dl(Op);
  EVT PtrVT = Op.getValueType();

  // No chain of frames to follow: 0, as GCC documents for an unknown caller.
  if (Depth > 0)
    return DAG.getConstant(0, dl, PtrVT);

  // Just load the return address (in an all-far program, one in the trampoline).
  SDValue RetAddrFI = getReturnAddressFrameIndex(DAG);
  return DAG.getNode(ISD::ZERO_EXTEND, dl, PtrVT,
                     DAG.getLoad(MVT::i16, dl, DAG.getEntryNode(), RetAddrFI, MachinePointerInfo()));
}

SDValue FR6809TargetLowering::LowerFRAMEADDR(SDValue Op,
                                             SelectionDAG &DAG) const {
  MachineFrameInfo &MFI = DAG.getMachineFunction().getFrameInfo();
  MFI.setFrameAddressIsTaken(true);

  EVT VT = Op.getValueType();
  SDLoc dl(Op);  // FIXME probably not meaningful
  unsigned Depth = Op.getConstantOperandVal(0);
  // The physical address of the return address; nothing for a caller's frame. (U is not a frame pointer here.)
  return Depth ? DAG.getConstant(0, dl, VT) : getReturnAddressFrameIndex(DAG);
}

SDValue FR6809TargetLowering::LowerVASTART(SDValue Op,
                                           SelectionDAG &DAG) const {
  MachineFunction &MF = DAG.getMachineFunction();
  FR6809MachineFunctionInfo *FuncInfo = MF.getInfo<FR6809MachineFunctionInfo>();

  SDValue Ptr = Op.getOperand(1);
  EVT PtrVT = Ptr.getValueType();

  // Address of the first vararg argument (the caller's P7, see LowerCCCArguments)
  SDValue First = DAG.getNode(
      ISD::ADD, SDLoc(Op), PtrVT,
      DAG.getCopyFromReg(DAG.getEntryNode(), SDLoc(Op),
                         FuncInfo->getVarArgsPtrReg(), PtrVT),
      DAG.getConstant(FuncInfo->getVarArgsOffset(), SDLoc(Op), PtrVT));
  const Value *SV = cast<SrcValueSDNode>(Op.getOperand(2))->getValue();

  // Create a store of the address to the location operand
  return DAG.getStore(Op.getOperand(0), SDLoc(Op), First, Ptr,
                      MachinePointerInfo(SV));
}

SDValue FR6809TargetLowering::LowerJumpTable(SDValue Op,
                                             SelectionDAG &DAG) const {
    JumpTableSDNode *JT = cast<JumpTableSDNode>(Op);
    EVT PtrVT = Op.getValueType();
    SDValue Result = DAG.getTargetJumpTable(JT->getIndex(), PtrVT);
    return DAG.getNode(FR6809ISD::Wrapper, SDLoc(JT), PtrVT, Result);
}

// Switch dispatch. LLVM models the jump table as i32 (code pointers are i32),
// but a switch only ever branches to basic blocks *inside the current
// function*, which always lives in the 16-bit logical PC window where it runs
// (resident at its link address, or the $9xxx code window for a far function).
// So the dispatch is native 16-bit: the table holds 16-bit logical block
// addresses (emitJumpTableEntry emits 2-byte entries) and BR_JT16 does
// `jmp [d,x]`. The i32-ness is pure modelling noise we collapse here -- no MMR
// paging, no PIC; the table rides with the code.
SDValue FR6809TargetLowering::LowerBR_JT(SDValue Op, SelectionDAG &DAG) const {
  SDLoc DL(Op);
  SDValue Chain = Op.getOperand(0);
  SDValue Table = Op.getOperand(1);
  SDValue Index = Op.getOperand(2);
  // The jump-table operand may already be wrapped (LowerJumpTable); peel it to
  // recover the JumpTableSDNode and re-emit the index as a bare i16 target.
  if (Table.getOpcode() == FR6809ISD::Wrapper)
    Table = Table.getOperand(0);
  JumpTableSDNode *JT = cast<JumpTableSDNode>(Table);
  SDValue JTI = DAG.getTargetJumpTable(JT->getIndex(), MVT::i16);
  SDValue Idx16 = DAG.getNode(ISD::TRUNCATE, DL, MVT::i16, Index);
  return DAG.getNode(FR6809ISD::BR_JT16, DL, MVT::Other, Chain, JTI, Idx16);
}

// Computed goto (indirectbr). The target is an i32 code pointer (from &&label,
// materialised as MODBASE + linkaddr), but the label is always a basic block of
// the current function, which runs in the 16-bit logical PC window (resident at
// its link address, or the $9xxx code window for a far function). So we truncate
// the pointer to its low 16 bits and jump through X -- no MMR paging, no PIC.
// The i32 modelling is collapsed here exactly as BR_JT16 does for switches.
SDValue FR6809TargetLowering::LowerBRIND(SDValue Op, SelectionDAG &DAG) const {
  SDLoc DL(Op);
  SDValue Chain = Op.getOperand(0);
  SDValue Target = Op.getOperand(1);
  SDValue T16 = DAG.getNode(ISD::TRUNCATE, DL, MVT::i16, Target);
  return DAG.getNode(FR6809ISD::BRIND16, DL, MVT::Other, Chain, T16);
}

// Dynamic stack allocation (alloca / VLA). The hardware stack S is the only
// stack; we subtract the requested byte size from it (rounded up to keep S
// even) and return the new top as a 32-bit physical pointer. The frame pointer
// (U) installed by the prologue keeps the fixed locals addressable while S
// moves. The byte size is pointer-width (i32) but the stack is 16-bit, so it is
// truncated to i16 for the subtraction.
SDValue FR6809TargetLowering::LowerDYNAMIC_STACKALLOC(SDValue Op,
                                                      SelectionDAG &DAG) const {
  SDLoc DL(Op);
  SDValue Chain = Op.getOperand(0);
  SDValue Size = Op.getOperand(1);   // i32 byte count
  SDValue Size16 = DAG.getNode(ISD::TRUNCATE, DL, MVT::i16, Size);
  // More alignment than the stack's own 2: take that much more and round the address up.
  Align A = cast<ConstantSDNode>(Op.getOperand(2))->getMaybeAlignValue().valueOrOne();
  if (A > Align(2))
    Size16 = DAG.getNode(ISD::ADD, DL, MVT::i16, Size16,
                         DAG.getConstant(A.value() - 2, DL, MVT::i16));
  // Round up to a multiple of 2 so S stays even: (size + 1) & ~1.
  Size16 = DAG.getNode(ISD::ADD, DL, MVT::i16, Size16,
                       DAG.getConstant(1, DL, MVT::i16));
  Size16 = DAG.getNode(ISD::AND, DL, MVT::i16, Size16,
                       DAG.getConstant(0xFFFE, DL, MVT::i16));
  SDValue Alloc = DAG.getNode(FR6809ISD::ALLOCA, DL,
                              DAG.getVTList(MVT::i32, MVT::Other), Chain, Size16);
  SDValue Ptr = Alloc.getValue(0);
  if (A > Align(2)) {
    Ptr = DAG.getNode(ISD::ADD, DL, MVT::i32, Ptr, DAG.getConstant(A.value() - 1, DL, MVT::i32));
    Ptr = DAG.getNode(ISD::AND, DL, MVT::i32, Ptr, DAG.getSignedConstant(-(int64_t)A.value(), DL, MVT::i32));
  }
  // (pointer, chain)
  return DAG.getMergeValues({Ptr, Alloc.getValue(1)}, DL);
}

bool FR6809TargetLowering::isTruncateFree(Type *Ty1,
                                          Type *Ty2) const {
  if (!Ty1->isIntegerTy() || !Ty2->isIntegerTy())
    return false;

  return (Ty1->getPrimitiveSizeInBits().getFixedValue() >
          Ty2->getPrimitiveSizeInBits().getFixedValue());
}

bool FR6809TargetLowering::isTruncateFree(EVT VT1, EVT VT2) const {
  if (!VT1.isInteger() || !VT2.isInteger())
    return false;

  return (VT1.getFixedSizeInBits() > VT2.getFixedSizeInBits());
}

bool FR6809TargetLowering::isZExtFree(Type *Ty1, Type *Ty2) const {
  // FR6809 implicitly zero-extends 8-bit results in 16-bit registers.
  return false && Ty1->isIntegerTy(8) && Ty2->isIntegerTy(16);
}

bool FR6809TargetLowering::isZExtFree(EVT VT1, EVT VT2) const {
  // FR6809 implicitly zero-extends 8-bit results in 16-bit registers.
  return false && VT1 == MVT::i8 && VT2 == MVT::i16;
}

//===----------------------------------------------------------------------===//
//  Other Lowering Code
//===----------------------------------------------------------------------===//

MachineBasicBlock *
FR6809TargetLowering::EmitShiftInstr(MachineInstr &MI,
                                     MachineBasicBlock *BB) const {
  MachineFunction *F = BB->getParent();
  MachineRegisterInfo &RI = F->getRegInfo();
  DebugLoc dl = MI.getDebugLoc();
  const TargetInstrInfo &TII = *F->getSubtarget().getInstrInfo();

  unsigned Opc;
  const TargetRegisterClass * RC;
  switch (MI.getOpcode()) {
  default: llvm_unreachable("Invalid shift opcode!");
  // 128-bit variable shifts: loop the single-step template (8-64 bits are templates with their own loop).
  case FR6809::Shl128:
    Opc = FR6809::SHL1vm128;
    RC = &FR6809::GR128RegClass;
    break;
  case FR6809::Srl128:
    Opc = FR6809::LSR1vm128;
    RC = &FR6809::GR128RegClass;
    break;
  case FR6809::Sra128:
    Opc = FR6809::ASR1vm128;
    RC = &FR6809::GR128RegClass;
    break;
  }

  const BasicBlock *LLVM_BB = BB->getBasicBlock();
  MachineFunction::iterator I = ++BB->getIterator();

  // Create loop block
  MachineBasicBlock *LoopBB = F->CreateMachineBasicBlock(LLVM_BB);
  MachineBasicBlock *RemBB  = F->CreateMachineBasicBlock(LLVM_BB);

  F->insert(I, LoopBB);
  F->insert(I, RemBB);

  // Update machine-CFG edges by transferring all successors of the current
  // block to the block containing instructions after shift.
  RemBB->splice(RemBB->begin(), BB, std::next(MachineBasicBlock::iterator(MI)),
                BB->end());
  RemBB->transferSuccessorsAndUpdatePHIs(BB);

  // Add edges BB => LoopBB => RemBB, BB => RemBB, LoopBB => LoopBB
  BB->addSuccessor(LoopBB);
  BB->addSuccessor(RemBB);
  LoopBB->addSuccessor(RemBB);
  LoopBB->addSuccessor(LoopBB);

  Register ShiftAmtReg = RI.createVirtualRegister(&FR6809::GR8RegClass);
  Register ShiftAmtReg2 = RI.createVirtualRegister(&FR6809::GR8RegClass);
  Register ShiftReg = RI.createVirtualRegister(RC);
  Register ShiftReg2 = RI.createVirtualRegister(RC);
  Register ShiftAmtSrcReg = MI.getOperand(2).getReg();
  Register SrcReg = MI.getOperand(1).getReg();
  Register DstReg = MI.getOperand(0).getReg();

  // BB:
  // cmp 0, N
  // je RemBB
  BuildMI(BB, dl, TII.get(FR6809::CMPvm8i))
    .addReg(ShiftAmtSrcReg).addImm(0);
  BuildMI(BB, dl, TII.get(FR6809::JCC))
    .addMBB(RemBB)
    .addImm(FR6809CC::COND_E);

  // LoopBB:
  // ShiftReg = phi [%SrcReg, BB], [%ShiftReg2, LoopBB]
  // ShiftAmt = phi [%N, BB],      [%ShiftAmt2, LoopBB]
  // ShiftReg2 = shift ShiftReg
  // ShiftAmt2 = ShiftAmt - 1;
  BuildMI(LoopBB, dl, TII.get(FR6809::PHI), ShiftReg)
    .addReg(SrcReg).addMBB(BB)
    .addReg(ShiftReg2).addMBB(LoopBB);
  BuildMI(LoopBB, dl, TII.get(FR6809::PHI), ShiftAmtReg)
    .addReg(ShiftAmtSrcReg).addMBB(BB)
    .addReg(ShiftAmtReg2).addMBB(LoopBB);
  // Every shift step is now a single-operand direct-page VM template
  // (SHL1vm*/LSR1vm*/ASR1vm* for 8/16/32 bit).
  BuildMI(LoopBB, dl, TII.get(Opc), ShiftReg2)
    .addReg(ShiftReg);
  BuildMI(LoopBB, dl, TII.get(FR6809::SUBvm8i), ShiftAmtReg2)
    .addReg(ShiftAmtReg).addImm(1);
  BuildMI(LoopBB, dl, TII.get(FR6809::JCC))
    .addMBB(LoopBB)
    .addImm(FR6809CC::COND_NE);

  // RemBB:
  // DestReg = phi [%SrcReg, BB], [%ShiftReg, LoopBB]
  BuildMI(*RemBB, RemBB->begin(), dl, TII.get(FR6809::PHI), DstReg)
    .addReg(SrcReg).addMBB(BB)
    .addReg(ShiftReg2).addMBB(LoopBB);

  MI.eraseFromParent(); // The pseudo instruction is gone now.
  return RemBB;
}

MachineBasicBlock *
FR6809TargetLowering::EmitInstrWithCustomInserter(MachineInstr &MI,
                                                  MachineBasicBlock *BB) const {
  unsigned Opc = MI.getOpcode();

  if (Opc == FR6809::Shl128 || Opc == FR6809::Srl128 || Opc == FR6809::Sra128)
    return EmitShiftInstr(MI, BB);

  const TargetInstrInfo &TII = *BB->getParent()->getSubtarget().getInstrInfo();
  DebugLoc dl = MI.getDebugLoc();

  assert((Opc == FR6809::Select16 || Opc == FR6809::Select8 ||
          Opc == FR6809::Select32 || Opc == FR6809::Select64 ||
          Opc == FR6809::Select128) &&
         "Unexpected instr type to insert");

  // To "insert" a SELECT instruction, we actually have to insert the diamond
  // control-flow pattern.  The incoming instruction knows the destination vreg
  // to set, the condition code register to branch on, the true/false values to
  // select between, and a branch opcode to use.
  const BasicBlock *LLVM_BB = BB->getBasicBlock();
  MachineFunction::iterator I = ++BB->getIterator();

  //  thisMBB:
  //  ...
  //   TrueVal = ...
  //   cmpTY ccX, r1, r2
  //   jCC copy1MBB
  //   fallthrough --> copy0MBB
  MachineBasicBlock *thisMBB = BB;
  MachineFunction *F = BB->getParent();
  MachineBasicBlock *copy0MBB = F->CreateMachineBasicBlock(LLVM_BB);
  MachineBasicBlock *copy1MBB = F->CreateMachineBasicBlock(LLVM_BB);
  F->insert(I, copy0MBB);
  F->insert(I, copy1MBB);
  // Update machine-CFG edges by transferring all successors of the current
  // block to the new block which will contain the Phi node for the select.
  copy1MBB->splice(copy1MBB->begin(), BB,
                   std::next(MachineBasicBlock::iterator(MI)), BB->end());
  copy1MBB->transferSuccessorsAndUpdatePHIs(BB);
  // Next, add the true and fallthrough blocks as its successors.
  BB->addSuccessor(copy0MBB);
  BB->addSuccessor(copy1MBB);

  BuildMI(BB, dl, TII.get(FR6809::JCC))
      .addMBB(copy1MBB)
      .addImm(MI.getOperand(3).getImm());

  //  copy0MBB:
  //   %FalseValue = ...
  //   # fallthrough to copy1MBB
  BB = copy0MBB;

  // Update machine-CFG edges
  BB->addSuccessor(copy1MBB);

  //  copy1MBB:
  //   %Result = phi [ %FalseValue, copy0MBB ], [ %TrueValue, thisMBB ]
  //  ...
  BB = copy1MBB;
  BuildMI(*BB, BB->begin(), dl, TII.get(FR6809::PHI), MI.getOperand(0).getReg())
      .addReg(MI.getOperand(2).getReg())
      .addMBB(copy0MBB)
      .addReg(MI.getOperand(1).getReg())
      .addMBB(thisMBB);

  MI.eraseFromParent(); // The pseudo instruction is gone now.
  return BB;
}
