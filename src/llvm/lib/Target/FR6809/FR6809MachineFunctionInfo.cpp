//===-- FR6809MachineFunctionInfo.cpp - FR6809 machine function info ------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "FR6809MachineFunctionInfo.h"

using namespace llvm;

void FR6809MachineFunctionInfo::anchor() { }

MachineFunctionInfo *FR6809MachineFunctionInfo::clone(
    BumpPtrAllocator &Allocator, MachineFunction &DestMF,
    const DenseMap<MachineBasicBlock *, MachineBasicBlock *> &Src2DstMBB)
    const {
  return DestMF.cloneInfo<FR6809MachineFunctionInfo>(*this);
}
