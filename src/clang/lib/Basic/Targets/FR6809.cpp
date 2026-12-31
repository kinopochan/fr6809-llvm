//===--- FR6809.cpp - Implement FR6809 target feature support -------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This file implements FR6809 TargetInfo objects.
//
//===----------------------------------------------------------------------===//

#include "FR6809.h"
#include "clang/Basic/MacroBuilder.h"

using namespace clang;
using namespace clang::targets;

// The real 6809 registers, for inline-asm clobber recognition. The backend's
// imaginary register file lives in the direct page, not in this list.
const char *const FR6809TargetInfo::GCCRegNames[] = {
    "a", "b", "d", "x", "y", "u", "s", "pc", "dp", "cc"
};

ArrayRef<const char *> FR6809TargetInfo::getGCCRegNames() const {
  return llvm::ArrayRef(GCCRegNames);
}

void FR6809TargetInfo::getTargetDefines(const LangOptions &Opts,
                                        MacroBuilder &Builder) const {
  Builder.defineMacro("FR6809");
  Builder.defineMacro("__FR6809__");
  Builder.defineMacro("__fr6809__");
  Builder.defineMacro("__6809__");
}
