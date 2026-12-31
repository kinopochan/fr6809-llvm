//=== FR6809MachineFunctionInfo.h - FR6809 machine function info -*- C++ -*-==//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This file declares FR6809-specific per-machine-function information.
//
//===----------------------------------------------------------------------===//

#ifndef LLVM_LIB_TARGET_FR6809_FR6809MACHINEFUNCTIONINFO_H
#define LLVM_LIB_TARGET_FR6809_FR6809MACHINEFUNCTIONINFO_H

#include "llvm/CodeGen/MachineFunction.h"

namespace llvm {

/// FR6809MachineFunctionInfo - This class is derived from MachineFunction and
/// contains private FR6809 target-specific information for each MachineFunction.
class FR6809MachineFunctionInfo : public MachineFunctionInfo {
  virtual void anchor();

  /// CalleeSavedFrameSize - Size of the callee-saved register portion of the
  /// stack frame in bytes.
  unsigned CalleeSavedFrameSize = 0;

  /// ReturnAddrIndex - FrameIndex for return slot.
  int ReturnAddrIndex = 0;

  /// VarArgsPtrReg / VarArgsOffset - the caller's pointer to its outgoing stack
  /// arguments, and where the variadic ones start from there.
  Register VarArgsPtrReg;
  int VarArgsOffset = 0;

  /// SRetReturnReg - Some subtargets require that sret lowering includes
  /// returning the value of the returned struct in a register. This field
  /// holds the virtual register into which the sret argument is passed.
  Register SRetReturnReg;

public:
  FR6809MachineFunctionInfo() = default;

  FR6809MachineFunctionInfo(const Function &F, const TargetSubtargetInfo *STI)
      : CalleeSavedFrameSize(0), ReturnAddrIndex(0), SRetReturnReg(0) {}

  MachineFunctionInfo *
  clone(BumpPtrAllocator &Allocator, MachineFunction &DestMF,
        const DenseMap<MachineBasicBlock *, MachineBasicBlock *> &Src2DstMBB)
      const override;

  unsigned getCalleeSavedFrameSize() const { return CalleeSavedFrameSize; }
  void setCalleeSavedFrameSize(unsigned bytes) { CalleeSavedFrameSize = bytes; }

  Register getSRetReturnReg() const { return SRetReturnReg; }
  void setSRetReturnReg(Register Reg) { SRetReturnReg = Reg; }

  int getRAIndex() const { return ReturnAddrIndex; }
  void setRAIndex(int Index) { ReturnAddrIndex = Index; }

  Register getVarArgsPtrReg() const { return VarArgsPtrReg; }
  void setVarArgsPtrReg(Register Reg) { VarArgsPtrReg = Reg; }
  int getVarArgsOffset() const { return VarArgsOffset; }
  void setVarArgsOffset(int Offset) { VarArgsOffset = Offset; }
};

} // End llvm namespace

#endif
