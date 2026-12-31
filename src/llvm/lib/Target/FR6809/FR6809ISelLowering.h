//===-- FR6809ISelLowering.h - FR6809 DAG Lowering Interface ----*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This file defines the interfaces that FR6809 uses to lower LLVM code into a
// selection DAG.
//
//===----------------------------------------------------------------------===//

#ifndef LLVM_LIB_TARGET_FR6809_FR6809ISELLOWERING_H
#define LLVM_LIB_TARGET_FR6809_FR6809ISELLOWERING_H

#include "FR6809.h"
#include "llvm/CodeGen/SelectionDAG.h"
#include "llvm/CodeGen/TargetLowering.h"

namespace llvm {
  class FR6809Subtarget;
  class FR6809TargetLowering : public TargetLowering {
  public:
    explicit FR6809TargetLowering(const TargetMachine &TM,
                                  const FR6809Subtarget &STI);

    MVT getScalarShiftAmountTy(const DataLayout &, EVT) const override {
      return MVT::i8;
    }

    MVT::SimpleValueType getCmpLibcallReturnType() const override {
      return MVT::i16;
    }

    // SETCC results are i16: the compare machinery (FR6809ISD::CMP) is 8/16-bit,
    // and pointers are i32, so the default (pointer-width = i32) booleans would
    // produce unsupported i32 compares. i16 matches the boolean register width.
    EVT getSetCCResultType(const DataLayout &DL, LLVMContext &Ctx,
                           EVT VT) const override {
      if (!VT.isVector())
        return MVT::i16;
      return VT.changeVectorElementTypeToInteger();
    }

    // This VM is byte-addressable: every access goes through a paging helper
    // (byte/word granular) or, for resident data, two 16-bit halves -- there is
    // no hardware alignment requirement. So any access is allowed at any
    // alignment (and is "fast"). Without this, an under-aligned wide load (e.g.
    // a 1-aligned `load ptr` of a code-pointer table) gets scalarised into
    // byte loads, which then have no i32 ext-load pattern.
    bool allowsMisalignedMemoryAccesses(EVT, unsigned, Align,
                                        MachineMemOperand::Flags,
                                        unsigned *Fast) const override {
      if (Fast)
        *Fast = 1;
      return true;
    }

    // half immediates are materialised directly (see the fpimm pattern), so keep
    // ConstantFP as a node rather than spilling it to a constant pool.
    bool isFPImmLegal(const APFloat &, EVT VT,
                      bool ForCodeSize) const override {
      return VT == MVT::f16;
    }

    /// LowerOperation - Provide custom lowering hooks for some operations.
    SDValue LowerOperation(SDValue Op, SelectionDAG &DAG) const override;

    SDValue LowerBitField(SDValue Op, SelectionDAG &DAG) const;
  SDValue LowerMUL(SDValue Op, SelectionDAG &DAG) const;
  SDValue LowerShifts(SDValue Op, SelectionDAG &DAG) const;
    SDValue LowerCountOp(SDValue Op, SelectionDAG &DAG) const;
    SDValue LowerXMULO(SDValue Op, SelectionDAG &DAG) const;
    SDValue LowerDIVREM(SDValue Op, SelectionDAG &DAG) const;
    SDValue LowerGlobalAddress(SDValue Op, SelectionDAG &DAG) const;
    SDValue LowerBlockAddress(SDValue Op, SelectionDAG &DAG) const;
    SDValue LowerExternalSymbol(SDValue Op, SelectionDAG &DAG) const;
    SDValue LowerBR_CC(SDValue Op, SelectionDAG &DAG) const;
    SDValue LowerSETCC(SDValue Op, SelectionDAG &DAG) const;
    SDValue LowerFP16Call(const SDLoc &DL, SelectionDAG &DAG, const char *Name,
                          MVT RetVT, ArrayRef<SDValue> Ops) const;
    SDValue LowerFP16Binop(SDValue Op, SelectionDAG &DAG,
                           const char *Name) const;
    SDValue LowerFP16Unary(SDValue Op, SelectionDAG &DAG, const char *Name,
                           MVT RetVT) const;
    SDValue LowerIntToFP16(SDValue Op, SelectionDAG &DAG) const;
    SDValue LowerFP16ToInt(SDValue Op, SelectionDAG &DAG) const;
    SDValue PerformDAGCombine(SDNode *N, DAGCombinerInfo &DCI) const override;
    bool rewriteF16Compare(SDValue &LHS, SDValue &RHS, ISD::CondCode &CC,
                           const SDLoc &DL, SelectionDAG &DAG) const;
    // 64-bit comparison support: same hi/lo decomposition, one level up (the
    // halves are i32 SETCCs, lowered in turn by LowerSETCC).
      bool rewriteI64Compare(SDValue &LHS, SDValue &RHS, ISD::CondCode &CC,
                           const SDLoc &DL, SelectionDAG &DAG) const;
    // 128-bit comparison support: hi/lo decomposition into i64 tests.
    SDValue combineI128SetCC(SDValue A, SDValue B, ISD::CondCode CC,
                             const SDLoc &DL, SelectionDAG &DAG) const;
    bool rewriteI128Compare(SDValue &LHS, SDValue &RHS, ISD::CondCode &CC,
                            const SDLoc &DL, SelectionDAG &DAG) const;
    SDValue LowerConstantI128(SDValue Op, SelectionDAG &DAG) const;
    SDValue LowerFP16Select(SDValue Op, SelectionDAG &DAG) const;
    SDValue LowerSELECT_CC(SDValue Op, SelectionDAG &DAG) const;
    SDValue LowerSIGN_EXTEND(SDValue Op, SelectionDAG &DAG) const;
    SDValue LowerRETURNADDR(SDValue Op, SelectionDAG &DAG) const;
    SDValue LowerFRAMEADDR(SDValue Op, SelectionDAG &DAG) const;
    SDValue LowerVASTART(SDValue Op, SelectionDAG &DAG) const;
    SDValue LowerJumpTable(SDValue Op, SelectionDAG &DAG) const;
    SDValue LowerBR_JT(SDValue Op, SelectionDAG &DAG) const;
    SDValue LowerBRIND(SDValue Op, SelectionDAG &DAG) const;
    SDValue LowerDYNAMIC_STACKALLOC(SDValue Op, SelectionDAG &DAG) const;
    SDValue getReturnAddressFrameIndex(SelectionDAG &DAG) const;

    TargetLowering::ConstraintType
    getConstraintType(StringRef Constraint) const override;
    std::pair<unsigned, const TargetRegisterClass *>
    getRegForInlineAsmConstraint(const TargetRegisterInfo *TRI,
                                 StringRef Constraint, MVT VT) const override;

    /// isTruncateFree - Return true if it's free to truncate a value of type
    /// Ty1 to type Ty2. e.g. On fr6809 it's free to truncate a i16 value in
    /// register R15W to i8 by referencing its sub-register R15B.
    bool isTruncateFree(Type *Ty1, Type *Ty2) const override;
    bool isTruncateFree(EVT VT1, EVT VT2) const override;

    /// isZExtFree - Return true if any actual instruction that defines a value
    /// of type Ty1 implicit zero-extends the value to Ty2 in the result
    /// register. This does not necessarily include registers defined in unknown
    /// ways, such as incoming arguments, or copies from unknown virtual
    /// registers. Also, if isTruncateFree(Ty2, Ty1) is true, this does not
    /// necessarily apply to truncate instructions. e.g. on fr6809, all
    /// instructions that define 8-bit values implicit zero-extend the result
    /// out to 16 bits.
    bool isZExtFree(Type *Ty1, Type *Ty2) const override;
    bool isZExtFree(EVT VT1, EVT VT2) const override;

    bool isLegalICmpImmediate(int64_t) const override;
    bool isLegalAddressingMode(const DataLayout &DL, const AddrMode &AM, Type *Ty,
                               unsigned AS, Instruction *I = nullptr) const override;
    bool shouldAvoidTransformToShift(EVT VT, unsigned Amount) const override;

    MachineBasicBlock *
    EmitInstrWithCustomInserter(MachineInstr &MI,
                                MachineBasicBlock *BB) const override;
    MachineBasicBlock *EmitShiftInstr(MachineInstr &MI,
                                      MachineBasicBlock *BB) const;

  private:
    SDValue LowerCCCCallTo(SDValue Chain, SDValue Callee,
                           CallingConv::ID CallConv, bool isVarArg,
                           bool isTailCall,
                           const SmallVectorImpl<ISD::OutputArg> &Outs,
                           const SmallVectorImpl<SDValue> &OutVals,
                           const SmallVectorImpl<ISD::InputArg> &Ins,
                           const SDLoc &dl, SelectionDAG &DAG,
                           SmallVectorImpl<SDValue> &InVals) const;

    SDValue LowerCCCArguments(SDValue Chain, CallingConv::ID CallConv,
                              bool isVarArg,
                              const SmallVectorImpl<ISD::InputArg> &Ins,
                              const SDLoc &dl, SelectionDAG &DAG,
                              SmallVectorImpl<SDValue> &InVals) const;

    SDValue LowerCallResult(SDValue Chain, SDValue InGlue,
                            CallingConv::ID CallConv, bool isVarArg,
                            const SmallVectorImpl<ISD::InputArg> &Ins,
                            const SDLoc &dl, SelectionDAG &DAG,
                            SmallVectorImpl<SDValue> &InVals) const;

    SDValue
    LowerFormalArguments(SDValue Chain, CallingConv::ID CallConv, bool isVarArg,
                         const SmallVectorImpl<ISD::InputArg> &Ins,
                         const SDLoc &dl, SelectionDAG &DAG,
                         SmallVectorImpl<SDValue> &InVals) const override;
    SDValue
      LowerCall(TargetLowering::CallLoweringInfo &CLI,
                SmallVectorImpl<SDValue> &InVals) const override;

    bool CanLowerReturn(CallingConv::ID CallConv,
                        MachineFunction &MF,
                        bool IsVarArg,
                        const SmallVectorImpl<ISD::OutputArg> &Outs,
                        LLVMContext &Context, const Type *RetTy) const override;

    SDValue LowerReturn(SDValue Chain, CallingConv::ID CallConv, bool isVarArg,
                        const SmallVectorImpl<ISD::OutputArg> &Outs,
                        const SmallVectorImpl<SDValue> &OutVals,
                        const SDLoc &dl, SelectionDAG &DAG) const override;

    EVT getTypeForExtReturn(LLVMContext &Context, EVT VT,
                            ISD::NodeType ExtendKind) const override;

    // Single core, no atomic instructions: every atomic operation lowers to its
    // plain (non-atomic) equivalent, which is correct without concurrency.
    // AtomicExpandPass rewrites them before instruction selection.
    AtomicExpansionKind shouldExpandAtomicLoadInIR(LoadInst *LI) const override;
    AtomicExpansionKind
        shouldExpandAtomicStoreInIR(StoreInst *SI) const override;
    AtomicExpansionKind
        shouldExpandAtomicRMWInIR(const AtomicRMWInst *RMW) const override;
    AtomicExpansionKind
        shouldExpandAtomicCmpXchgInIR(const AtomicCmpXchgInst *CI) const override;
  };
} // namespace llvm

#endif
