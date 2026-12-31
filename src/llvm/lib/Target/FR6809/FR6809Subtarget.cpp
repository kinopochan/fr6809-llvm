//===-- FR6809Subtarget.cpp - FR6809 Subtarget Information ----------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This file implements the FR6809 specific subclass of TargetSubtargetInfo.
//
//===----------------------------------------------------------------------===//

#include "FR6809Subtarget.h"
#include "FR6809SelectionDAGInfo.h"
#include "llvm/MC/TargetRegistry.h"

using namespace llvm;

#define DEBUG_TYPE "fr6809-subtarget"

#define GET_SUBTARGETINFO_TARGET_DESC
#define GET_SUBTARGETINFO_CTOR
#include "FR6809GenSubtargetInfo.inc"

void FR6809Subtarget::anchor() { }

FR6809Subtarget &
FR6809Subtarget::initializeSubtargetDependencies(StringRef CPU, StringRef FS) {
  ExtendedInsts = false;
  HasSIMD16 = false;
  HasMMRPort = false;

  StringRef CPUName = CPU;
  // 既定は doremi-kintex (2026-11-23、ズレ防止のため今の主な機種に合わせた)。doremi_v2 は -mcpu=fr6809v2
  // (clang からは -Xclang -target-feature -Xclang -simd16) と、ランタイムの FP16RT=fp16 DEREFRT=deref
  if (CPUName.empty())
    CPUName = "fr6809k";

  ParseSubtargetFeatures(CPUName, /*TuneCPU*/ CPUName, FS);

  return *this;
}

FR6809Subtarget::FR6809Subtarget(const Triple &TT, const std::string &CPU,
                                 const std::string &FS, const TargetMachine &TM)
    : FR6809GenSubtargetInfo(TT, CPU, /*TuneCPU*/ CPU, FS),
      InstrInfo(initializeSubtargetDependencies(CPU, FS)), TLInfo(TM, *this),
      FrameLowering(*this) {
  TSInfo = std::make_unique<FR6809SelectionDAGInfo>();
}

FR6809Subtarget::~FR6809Subtarget() = default;

const SelectionDAGTargetInfo *FR6809Subtarget::getSelectionDAGInfo() const {
  return TSInfo.get();
}

void FR6809Subtarget::initLibcallLoweringInfo(LibcallLoweringInfo &Info) const {
  // FR6809 has no MSP430 hardware multiplier and no divide instruction. Use the
  // standard libgcc integer names; all are hand-written in 6809 asm
  // (fr6809_rt.s) -- multiply from the core's 8x8 MUL, divide/modulo by
  // shift-subtract. (__hi3 = 16-bit, __si3 = 32-bit.)
  Info.setLibcallImpl(RTLIB::MUL_I16,  RTLIB::impl___mulhi3);
  Info.setLibcallImpl(RTLIB::MUL_I32,  RTLIB::impl___mulsi3);
  Info.setLibcallImpl(RTLIB::SDIV_I16, RTLIB::impl___divhi3);
  Info.setLibcallImpl(RTLIB::UDIV_I16, RTLIB::impl___udivhi3);
  Info.setLibcallImpl(RTLIB::SREM_I16, RTLIB::impl___modhi3);
  Info.setLibcallImpl(RTLIB::UREM_I16, RTLIB::impl___umodhi3);
  Info.setLibcallImpl(RTLIB::SDIV_I32, RTLIB::impl___divsi3);
  Info.setLibcallImpl(RTLIB::UDIV_I32, RTLIB::impl___udivsi3);
  Info.setLibcallImpl(RTLIB::SREM_I32, RTLIB::impl___modsi3);
  Info.setLibcallImpl(RTLIB::UREM_I32, RTLIB::impl___umodsi3);
  // 64-bit (long) mul/div/rem and variable shifts (__di3 = 64-bit).
  Info.setLibcallImpl(RTLIB::MUL_I64,  RTLIB::impl___muldi3);
  Info.setLibcallImpl(RTLIB::SDIV_I64, RTLIB::impl___divdi3);
  Info.setLibcallImpl(RTLIB::UDIV_I64, RTLIB::impl___udivdi3);
  Info.setLibcallImpl(RTLIB::SREM_I64, RTLIB::impl___moddi3);
  Info.setLibcallImpl(RTLIB::UREM_I64, RTLIB::impl___umoddi3);
  Info.setLibcallImpl(RTLIB::SHL_I64,  RTLIB::impl___ashldi3);
  Info.setLibcallImpl(RTLIB::SRL_I64,  RTLIB::impl___lshrdi3);
  Info.setLibcallImpl(RTLIB::SRA_I64,  RTLIB::impl___ashrdi3);
  // 128-bit mul/div/rem and variable shifts (__ti3 = 128-bit).
  Info.setLibcallImpl(RTLIB::MUL_I128,  RTLIB::impl___multi3);
  Info.setLibcallImpl(RTLIB::SDIV_I128, RTLIB::impl___divti3);
  Info.setLibcallImpl(RTLIB::UDIV_I128, RTLIB::impl___udivti3);
  Info.setLibcallImpl(RTLIB::SREM_I128, RTLIB::impl___modti3);
  Info.setLibcallImpl(RTLIB::UREM_I128, RTLIB::impl___umodti3);
  Info.setLibcallImpl(RTLIB::SHL_I128,  RTLIB::impl___ashlti3);
  Info.setLibcallImpl(RTLIB::SRL_I128,  RTLIB::impl___lshrti3);
  Info.setLibcallImpl(RTLIB::SRA_I128,  RTLIB::impl___ashrti3);

  // Count leading zeros / population count (LowerCountOp emits these). The
  // generic inline expansion blew up with our one-template-per-bit wide shifts.
  Info.setLibcallImpl(RTLIB::CTLZ_I32,   RTLIB::impl___clzsi2);
  Info.setLibcallImpl(RTLIB::CTLZ_I64,   RTLIB::impl___clzdi2);
  Info.setLibcallImpl(RTLIB::CTLZ_I128,  RTLIB::impl___clzti2);
  Info.setLibcallImpl(RTLIB::CTPOP_I32,  RTLIB::impl___popcountsi2);
  Info.setLibcallImpl(RTLIB::CTPOP_I64,  RTLIB::impl___popcountdi2);
  Info.setLibcallImpl(RTLIB::CTPOP_I128, RTLIB::impl___popcountti2);

  // memcpy is part of the runtime (rt_mem.s, needs the MMR's address port).
  // Without the name here every copy of more than 64 bytes became a byte loop
  // (32 instructions a byte; OpenTyrian's showNormal, 2026-12-21). memset and
  // memmove go to rt_memset.s under names of their own (FR6809SelectionDAGInfo).
  if (hasMMRPort()) {
    Info.setLibcallImpl(RTLIB::MEMCPY, RTLIB::impl_memcpy);
    Info.setLibcallImpl(RTLIB::MEMSET, RTLIB::impl_memset);
    Info.setLibcallImpl(RTLIB::MEMMOVE, RTLIB::impl_memmove);
  }

  // Signed i128 overflow-checked multiply (LowerXMULO's SMULO path).
  Info.setLibcallImpl(RTLIB::MULO_I128,  RTLIB::impl___muloti4);

  // Soft double (f64). There is no f64 in hardware (the FPU is f16), so the type
  // legalizer softens f64 to libgcc calls -- which need their impl names set,
  // like the integer libcalls above. core uses f64 only in float-formatting
  // helpers (e.g. pow2_to_pow10). The runtime bodies are needed only at link.
  // half <-> float / double (2027-01-01): compiler-rt.
  Info.setLibcallImpl(RTLIB::FPEXT_F16_F32,   RTLIB::impl___extendhfsf2);
  Info.setLibcallImpl(RTLIB::FPROUND_F32_F16, RTLIB::impl___truncsfhf2);
  Info.setLibcallImpl(RTLIB::FPROUND_F64_F16, RTLIB::impl___truncdfhf2);

  // Math functions by their C names. clang turns floor() etc. into these nodes (all of them with
  // -fno-math-errno); without a name here the compiler stopped (2026-12-20, gcc.c-torture float-floor).
  Info.setLibcallImpl(RTLIB::FLOOR_F32, RTLIB::impl_floorf);
  Info.setLibcallImpl(RTLIB::FLOOR_F64, RTLIB::impl_floor);
  Info.setLibcallImpl(RTLIB::CEIL_F32, RTLIB::impl_ceilf);
  Info.setLibcallImpl(RTLIB::CEIL_F64, RTLIB::impl_ceil);
  Info.setLibcallImpl(RTLIB::TRUNC_F32, RTLIB::impl_truncf);
  Info.setLibcallImpl(RTLIB::TRUNC_F64, RTLIB::impl_trunc);
  Info.setLibcallImpl(RTLIB::RINT_F32, RTLIB::impl_rintf);
  Info.setLibcallImpl(RTLIB::RINT_F64, RTLIB::impl_rint);
  Info.setLibcallImpl(RTLIB::NEARBYINT_F32, RTLIB::impl_nearbyintf);
  Info.setLibcallImpl(RTLIB::NEARBYINT_F64, RTLIB::impl_nearbyint);
  Info.setLibcallImpl(RTLIB::ROUND_F32, RTLIB::impl_roundf);
  Info.setLibcallImpl(RTLIB::ROUND_F64, RTLIB::impl_round);
  Info.setLibcallImpl(RTLIB::ROUNDEVEN_F32, RTLIB::impl_roundevenf);
  Info.setLibcallImpl(RTLIB::ROUNDEVEN_F64, RTLIB::impl_roundeven);
  Info.setLibcallImpl(RTLIB::SQRT_F32, RTLIB::impl_sqrtf);
  Info.setLibcallImpl(RTLIB::SQRT_F64, RTLIB::impl_sqrt);
  Info.setLibcallImpl(RTLIB::SIN_F32, RTLIB::impl_sinf);
  Info.setLibcallImpl(RTLIB::SIN_F64, RTLIB::impl_sin);
  Info.setLibcallImpl(RTLIB::COS_F32, RTLIB::impl_cosf);
  Info.setLibcallImpl(RTLIB::COS_F64, RTLIB::impl_cos);
  Info.setLibcallImpl(RTLIB::TAN_F32, RTLIB::impl_tanf);
  Info.setLibcallImpl(RTLIB::TAN_F64, RTLIB::impl_tan);
  Info.setLibcallImpl(RTLIB::ASIN_F32, RTLIB::impl_asinf);
  Info.setLibcallImpl(RTLIB::ASIN_F64, RTLIB::impl_asin);
  Info.setLibcallImpl(RTLIB::ACOS_F32, RTLIB::impl_acosf);
  Info.setLibcallImpl(RTLIB::ACOS_F64, RTLIB::impl_acos);
  Info.setLibcallImpl(RTLIB::ATAN_F32, RTLIB::impl_atanf);
  Info.setLibcallImpl(RTLIB::ATAN_F64, RTLIB::impl_atan);
  Info.setLibcallImpl(RTLIB::ATAN2_F32, RTLIB::impl_atan2f);
  Info.setLibcallImpl(RTLIB::ATAN2_F64, RTLIB::impl_atan2);
  Info.setLibcallImpl(RTLIB::SINH_F32, RTLIB::impl_sinhf);
  Info.setLibcallImpl(RTLIB::SINH_F64, RTLIB::impl_sinh);
  Info.setLibcallImpl(RTLIB::COSH_F32, RTLIB::impl_coshf);
  Info.setLibcallImpl(RTLIB::COSH_F64, RTLIB::impl_cosh);
  Info.setLibcallImpl(RTLIB::TANH_F32, RTLIB::impl_tanhf);
  Info.setLibcallImpl(RTLIB::TANH_F64, RTLIB::impl_tanh);
  Info.setLibcallImpl(RTLIB::EXP_F32, RTLIB::impl_expf);
  Info.setLibcallImpl(RTLIB::EXP_F64, RTLIB::impl_exp);
  Info.setLibcallImpl(RTLIB::EXP2_F32, RTLIB::impl_exp2f);
  Info.setLibcallImpl(RTLIB::EXP2_F64, RTLIB::impl_exp2);
  Info.setLibcallImpl(RTLIB::EXP10_F32, RTLIB::impl_exp10f);
  Info.setLibcallImpl(RTLIB::EXP10_F64, RTLIB::impl_exp10);
  Info.setLibcallImpl(RTLIB::LOG_F32, RTLIB::impl_logf);
  Info.setLibcallImpl(RTLIB::LOG_F64, RTLIB::impl_log);
  Info.setLibcallImpl(RTLIB::LOG2_F32, RTLIB::impl_log2f);
  Info.setLibcallImpl(RTLIB::LOG2_F64, RTLIB::impl_log2);
  Info.setLibcallImpl(RTLIB::LOG10_F32, RTLIB::impl_log10f);
  Info.setLibcallImpl(RTLIB::LOG10_F64, RTLIB::impl_log10);
  Info.setLibcallImpl(RTLIB::FMAX_F32, RTLIB::impl_fmaxf);
  Info.setLibcallImpl(RTLIB::FMAX_F64, RTLIB::impl_fmax);
  Info.setLibcallImpl(RTLIB::FMIN_F32, RTLIB::impl_fminf);
  Info.setLibcallImpl(RTLIB::FMIN_F64, RTLIB::impl_fmin);
  Info.setLibcallImpl(RTLIB::POW_F32, RTLIB::impl_powf);
  Info.setLibcallImpl(RTLIB::POW_F64, RTLIB::impl_pow);
  Info.setLibcallImpl(RTLIB::FMA_F32, RTLIB::impl_fmaf);
  Info.setLibcallImpl(RTLIB::FMA_F64, RTLIB::impl_fma);
  Info.setLibcallImpl(RTLIB::LDEXP_F32, RTLIB::impl_ldexpf);
  Info.setLibcallImpl(RTLIB::LDEXP_F64, RTLIB::impl_ldexp);
  Info.setLibcallImpl(RTLIB::FREXP_F32, RTLIB::impl_frexpf);
  Info.setLibcallImpl(RTLIB::FREXP_F64, RTLIB::impl_frexp);
  Info.setLibcallImpl(RTLIB::LROUND_F32, RTLIB::impl_lroundf);
  Info.setLibcallImpl(RTLIB::LROUND_F64, RTLIB::impl_lround);
  Info.setLibcallImpl(RTLIB::LLROUND_F32, RTLIB::impl_llroundf);
  Info.setLibcallImpl(RTLIB::LLROUND_F64, RTLIB::impl_llround);
  Info.setLibcallImpl(RTLIB::LRINT_F32, RTLIB::impl_lrintf);
  Info.setLibcallImpl(RTLIB::LRINT_F64, RTLIB::impl_lrint);
  Info.setLibcallImpl(RTLIB::LLRINT_F32, RTLIB::impl_llrintf);
  Info.setLibcallImpl(RTLIB::LLRINT_F64, RTLIB::impl_llrint);
  Info.setLibcallImpl(RTLIB::CBRT_F32, RTLIB::impl_cbrtf);
  Info.setLibcallImpl(RTLIB::CBRT_F64, RTLIB::impl_cbrt);
  Info.setLibcallImpl(RTLIB::REM_F32, RTLIB::impl_fmodf);
  Info.setLibcallImpl(RTLIB::REM_F64, RTLIB::impl_fmod);
  Info.setLibcallImpl(RTLIB::ADD_F64,  RTLIB::impl___adddf3);
  Info.setLibcallImpl(RTLIB::SUB_F64,  RTLIB::impl___subdf3);
  Info.setLibcallImpl(RTLIB::MUL_F64,  RTLIB::impl___muldf3);
  Info.setLibcallImpl(RTLIB::DIV_F64,  RTLIB::impl___divdf3);
  Info.setLibcallImpl(RTLIB::SINTTOFP_I32_F64, RTLIB::impl___floatsidf);
  Info.setLibcallImpl(RTLIB::SINTTOFP_I64_F64, RTLIB::impl___floatdidf);
  Info.setLibcallImpl(RTLIB::FPTOSINT_F64_I32, RTLIB::impl___fixdfsi);
  Info.setLibcallImpl(RTLIB::FPTOSINT_F64_I64, RTLIB::impl___fixdfdi);
  Info.setLibcallImpl(RTLIB::OEQ_F64,  RTLIB::impl___eqdf2);
  Info.setLibcallImpl(RTLIB::UNE_F64,  RTLIB::impl___nedf2);
  Info.setLibcallImpl(RTLIB::OGE_F64,  RTLIB::impl___gedf2);
  Info.setLibcallImpl(RTLIB::OLT_F64,  RTLIB::impl___ltdf2);
  Info.setLibcallImpl(RTLIB::OLE_F64,  RTLIB::impl___ledf2);
  Info.setLibcallImpl(RTLIB::OGT_F64,  RTLIB::impl___gtdf2);
  Info.setLibcallImpl(RTLIB::UO_F64,   RTLIB::impl___unorddf2);
  Info.setLibcallImpl(RTLIB::UINTTOFP_I32_F64, RTLIB::impl___floatunsidf);
  Info.setLibcallImpl(RTLIB::UINTTOFP_I64_F64, RTLIB::impl___floatundidf);
  Info.setLibcallImpl(RTLIB::FPTOUINT_F64_I32, RTLIB::impl___fixunsdfsi);
  Info.setLibcallImpl(RTLIB::FPTOUINT_F64_I64, RTLIB::impl___fixunsdfdi);

  // Soft float (f32), the same way (2026-12-19, for borrowed C such as DOOM).
  Info.setLibcallImpl(RTLIB::FPEXT_F32_F64, RTLIB::impl___extendsfdf2);
  Info.setLibcallImpl(RTLIB::FPROUND_F64_F32, RTLIB::impl___truncdfsf2);
  Info.setLibcallImpl(RTLIB::ADD_F32, RTLIB::impl___addsf3);
  Info.setLibcallImpl(RTLIB::SUB_F32, RTLIB::impl___subsf3);
  Info.setLibcallImpl(RTLIB::MUL_F32, RTLIB::impl___mulsf3);
  Info.setLibcallImpl(RTLIB::DIV_F32, RTLIB::impl___divsf3);
  Info.setLibcallImpl(RTLIB::SINTTOFP_I32_F32, RTLIB::impl___floatsisf);
  Info.setLibcallImpl(RTLIB::SINTTOFP_I64_F32, RTLIB::impl___floatdisf);
  Info.setLibcallImpl(RTLIB::UINTTOFP_I32_F32, RTLIB::impl___floatunsisf);
  Info.setLibcallImpl(RTLIB::UINTTOFP_I64_F32, RTLIB::impl___floatundisf);
  Info.setLibcallImpl(RTLIB::FPTOSINT_F32_I32, RTLIB::impl___fixsfsi);
  Info.setLibcallImpl(RTLIB::FPTOSINT_F32_I64, RTLIB::impl___fixsfdi);
  Info.setLibcallImpl(RTLIB::FPTOUINT_F32_I32, RTLIB::impl___fixunssfsi);
  Info.setLibcallImpl(RTLIB::FPTOUINT_F32_I64, RTLIB::impl___fixunssfdi);
  Info.setLibcallImpl(RTLIB::OEQ_F32, RTLIB::impl___eqsf2);
  Info.setLibcallImpl(RTLIB::UNE_F32, RTLIB::impl___nesf2);
  Info.setLibcallImpl(RTLIB::OGE_F32, RTLIB::impl___gesf2);
  Info.setLibcallImpl(RTLIB::OLT_F32, RTLIB::impl___ltsf2);
  Info.setLibcallImpl(RTLIB::OLE_F32, RTLIB::impl___lesf2);
  Info.setLibcallImpl(RTLIB::OGT_F32, RTLIB::impl___gtsf2);
  Info.setLibcallImpl(RTLIB::UO_F32, RTLIB::impl___unordsf2);
  Info.setLibcallImpl(RTLIB::FPEXT_F16_F32, RTLIB::impl___extendhfsf2);
  Info.setLibcallImpl(RTLIB::FPROUND_F32_F16, RTLIB::impl___truncsfhf2);
}
