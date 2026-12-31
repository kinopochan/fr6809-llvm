//===-- FR6809TargetInfo.cpp - FR6809 Target Implementation ---------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "TargetInfo/FR6809TargetInfo.h"
#include "llvm/MC/TargetRegistry.h"
#include "llvm/Support/Compiler.h"
using namespace llvm;

Target &llvm::getTheFR6809Target() {
  static Target TheFR6809Target;
  return TheFR6809Target;
}

extern "C" LLVM_ABI LLVM_EXTERNAL_VISIBILITY void
LLVMInitializeFR6809TargetInfo() {
  RegisterTarget<Triple::fr6809> X(getTheFR6809Target(), "fr6809",
                                   "FR6809 [experimental]", "FR6809");
}
