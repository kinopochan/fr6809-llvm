//===--- FR6809.h - Declare FR6809 target feature support -------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This file declares FR6809 TargetInfo objects. FR6809 is the "physical-memory
// native" 6809 (+MMR) target: a 16-bit big-endian core, but pointers are 32-bit
// flat physical addresses (every deref pages through the MMR window). So unlike
// a plain 6809/MSP430, int is 16-bit while pointers/long are 32-bit.
//
//===----------------------------------------------------------------------===//

#ifndef LLVM_CLANG_LIB_BASIC_TARGETS_FR6809_H
#define LLVM_CLANG_LIB_BASIC_TARGETS_FR6809_H

#include "clang/Basic/TargetInfo.h"
#include "clang/Basic/TargetOptions.h"
#include "llvm/Support/Compiler.h"
#include "llvm/TargetParser/Triple.h"

namespace clang {
namespace targets {

class LLVM_LIBRARY_VISIBILITY FR6809TargetInfo : public TargetInfo {
  static const char *const GCCRegNames[];

public:
  FR6809TargetInfo(const llvm::Triple &Triple, const TargetOptions &)
      : TargetInfo(Triple) {
    TLSSupported = false;
    BigEndian = true;                 // datalayout is "E-..."
    IntWidth = 16;
    IntAlign = 16;
    LongWidth = 32;                   // long must hold a (32-bit) pointer
    LongLongWidth = 64;
    LongAlign = LongLongAlign = 16;   // datalayout i32:16 / i64:16
    FloatWidth = 32;
    FloatAlign = 16;
    DoubleWidth = LongDoubleWidth = 64;
    DoubleAlign = LongDoubleAlign = 16;
    PointerWidth = 32;                // flat physical pointers (p:32:16)
    PointerAlign = 16;                // == i32/usize align; Rust requires usize
                                      // and pointers to be size- AND align-equal
    // half (_Float16 / __fp16) is a real type: doremi has a hardware FP16 FPU,
    // and the backend lowers half arithmetic to it. Mark it legal so clang does
    // not soft-promote half to float for arithmetic.
    HasFloat16 = true;
    HasFastHalfType = true;
    // Vectors (half4 = 8 bytes) need no more than 2-byte alignment here, and S is only 2-aligned and
    // never realigned: an 8-aligned half4 union on the stack turned `+6` into `| 6` and, once the
    // stack could not be realigned, into a dynamic alloca (sw/smp, 2026-12-18). Matches v64:16 in
    // the datalayout.
    MaxVectorAlign = 16;
    SuitableAlign = 16;
    DefaultAlignForAttributeAligned = 16;   // a bare __attribute__((aligned)): the same, not 128
    // size_t / ptrdiff_t / intptr_t must be as wide as a pointer (32-bit = long).
    SizeType = UnsignedLong;
    PtrDiffType = SignedLong;
    IntPtrType = SignedLong;
    IntMaxType = SignedLongLong;
    SigAtomicType = SignedLong;
    resetDataLayout();                // pull from Triple::computeDataLayout (single source)
  }
  void getTargetDefines(const LangOptions &Opts,
                        MacroBuilder &Builder) const override;

  llvm::SmallVector<Builtin::InfosShard> getTargetBuiltins() const override {
    return {};
  }

  bool allowsLargerPreferedTypeAlignment() const override { return false; }

  // half is a native type here (the backend lowers it to the FP16 unit). With the default (true) clang treats
  // half as "convert via intrinsics" and emits a constant-folded half (e.g. `const _Float16 K = 2.0; K + b`) in
  // its i16 storage form, so the binary op got (i16, half) operands and asserted (doremi-kintex sw/donut,
  // 2026-12-18). X86 returns false for the same reason.
  bool useFP16ConversionIntrinsics() const override { return false; }

  bool hasFeature(StringRef Feature) const override {
    return Feature == "fr6809" || (Feature == "int32" && IntWidth == 32);
  }

  // +int32: a 32-bit `int` (ILP32, like `long` and pointers already are), for building borrowed C that
  // assumes it. The default stays 16 bits, the width the machine is good at. Alignment stays 2 bytes.
  // Do not mix object files of both widths when they pass plain `int` to each other.
  bool handleTargetFeatures(std::vector<std::string> &Features,
                            DiagnosticsEngine &Diags) override {
    for (const std::string &F : Features) {
      if (F == "+int32")
        IntWidth = 32;
      else if (F == "-int32")
        IntWidth = 16;
    }
    return true;
  }

  ArrayRef<const char *> getGCCRegNames() const override;

  ArrayRef<TargetInfo::GCCRegAlias> getGCCRegAliases() const override {
    return {};
  }

  bool validateAsmConstraint(const char *&Name,
                             TargetInfo::ConstraintInfo &info) const override {
    return false;
  }

  std::string_view getClobbers() const override { return ""; }

  BuiltinVaListKind getBuiltinVaListKind() const override {
    return TargetInfo::CharPtrBuiltinVaList;
  }
};

} // namespace targets
} // namespace clang
#endif // LLVM_CLANG_LIB_BASIC_TARGETS_FR6809_H
