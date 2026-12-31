//===----------------------------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "FR6809SelectionDAGInfo.h"
#include "FR6809Subtarget.h"
#include "llvm/CodeGen/SelectionDAG.h"
#include "llvm/CodeGen/TargetLowering.h"

#define GET_SDNODE_DESC
#include "FR6809GenSDNodeInfo.inc"

using namespace llvm;

FR6809SelectionDAGInfo::FR6809SelectionDAGInfo()
    : SelectionDAGGenTargetInfo(FR6809GenSDNodeInfo) {}

FR6809SelectionDAGInfo::~FR6809SelectionDAGInfo() = default;

// rt_memset.s. Not the C names: a memset written in C would call itself, and the place of its arguments depends on the
// width of int.
static SDValue call(SelectionDAG &DAG, const SDLoc &DL, SDValue Chain, const char *Name, ArrayRef<SDValue> Ops) {
  LLVMContext &C = *DAG.getContext();
  const TargetLowering &TLI = DAG.getTargetLoweringInfo();
  TargetLowering::ArgListTy Args;
  for (SDValue O : Ops)
    Args.emplace_back(O, O.getValueType().getTypeForEVT(C));
  TargetLowering::CallLoweringInfo CLI(DAG);
  CLI.setDebugLoc(DL).setChain(Chain).setLibCallee(
      CallingConv::C, Type::getVoidTy(C), DAG.getExternalSymbol(Name, TLI.getPointerTy(DAG.getDataLayout())),
      std::move(Args)).setDiscardResult();
  return TLI.LowerCallTo(CLI).second;
}

SDValue FR6809SelectionDAGInfo::EmitTargetCodeForMemset(SelectionDAG &DAG, const SDLoc &dl, SDValue Chain, SDValue Dst,
                                                        SDValue Val, SDValue Size, Align, bool, bool AlwaysInline,
                                                        MachinePointerInfo) const {
  if (AlwaysInline || !DAG.getSubtarget<FR6809Subtarget>().hasMMRPort())
    return SDValue();
  return call(DAG, dl, Chain, "__rt_memset",
              {Dst, DAG.getZExtOrTrunc(Size, dl, MVT::i32), DAG.getAnyExtOrTrunc(Val, dl, MVT::i16)});
}

SDValue FR6809SelectionDAGInfo::EmitTargetCodeForMemmove(SelectionDAG &DAG, const SDLoc &dl, SDValue Chain, SDValue Dst,
                                                         SDValue Src, SDValue Size, Align, Align, bool, MachinePointerInfo,
                                                         MachinePointerInfo) const {
  if (!DAG.getSubtarget<FR6809Subtarget>().hasMMRPort())
    return SDValue();
  return call(DAG, dl, Chain, "__rt_memmove", {Dst, Src, DAG.getZExtOrTrunc(Size, dl, MVT::i32)});
}
