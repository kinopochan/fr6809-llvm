//===----------------------------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef LLVM_LIB_TARGET_FR6809_FR6809SELECTIONDAGINFO_H
#define LLVM_LIB_TARGET_FR6809_FR6809SELECTIONDAGINFO_H

#include "llvm/CodeGen/SelectionDAGTargetInfo.h"

#define GET_SDNODE_ENUM
#include "FR6809GenSDNodeInfo.inc"

namespace llvm {

class FR6809SelectionDAGInfo : public SelectionDAGGenTargetInfo {
public:
  FR6809SelectionDAGInfo();

  ~FR6809SelectionDAGInfo() override;

  SDValue EmitTargetCodeForMemset(SelectionDAG &DAG, const SDLoc &dl, SDValue Chain, SDValue Dst, SDValue Val, SDValue Size,
                                  Align Alignment, bool isVolatile, bool AlwaysInline,
                                  MachinePointerInfo DstPtrInfo) const override;
  SDValue EmitTargetCodeForMemmove(SelectionDAG &DAG, const SDLoc &dl, SDValue Chain, SDValue Dst, SDValue Src, SDValue Size,
                                   Align DstAlign, Align SrcAlign, bool isVolatile, MachinePointerInfo DstPtrInfo,
                                   MachinePointerInfo SrcPtrInfo) const override;
};

} // namespace llvm

#endif // LLVM_LIB_TARGET_FR6809_FR6809SELECTIONDAGINFO_H
