//==-- FR6809.h - Top-level interface for FR6809 representation --*- C++ -*-==//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This file contains the entry points for global functions defined in
// the LLVM FR6809 backend.
//
//===----------------------------------------------------------------------===//

#ifndef LLVM_LIB_TARGET_FR6809_FR6809_H
#define LLVM_LIB_TARGET_FR6809_FR6809_H

#include "MCTargetDesc/FR6809MCTargetDesc.h"
#include "llvm/Target/TargetMachine.h"

namespace FR6809CC {
  // FR6809 specific condition code.
  enum CondCodes {
    COND_E  = 0,  // aka COND_Z
    COND_NE = 1,  // aka COND_NZ
    COND_HS = 2,  // aka COND_C
    COND_LO = 3,  // aka COND_NC
    COND_GE = 4,
    COND_L  = 5,
    COND_N  = 6,  // jump if negative
    COND_NONE,    // unconditional

    COND_INVALID = -1
  };
}

namespace llvm {
class FunctionPass;
class FR6809TargetMachine;
class PassRegistry;

FunctionPass *createFR6809ISelDag(FR6809TargetMachine &TM,
                                  CodeGenOptLevel OptLevel);


FunctionPass *createFR6809WindowReusePass();
FunctionPass *createFR6809BigLocalsPass();
FunctionPass *createFR6809NarrowCountersPass();

void initializeFR6809AsmPrinterPass(PassRegistry &);
void initializeFR6809DAGToDAGISelLegacyPass(PassRegistry &);

} // namespace llvm

#endif
