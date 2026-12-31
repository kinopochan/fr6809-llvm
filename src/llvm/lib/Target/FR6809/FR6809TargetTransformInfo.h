//===-- FR6809TargetTransformInfo.h - FR6809 cost hooks ---------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// What loop strength reduction needs to know (OpenTyrian, 2026-12-21). A
// pointer is 32 bits: `base + index` costs six instructions and a step of an
// induction variable about as much, so the solution with the fewest
// instructions in the loop wins, before the one with the fewest registers (the
// registers are DP bytes; there are plenty). Together with
// FR6809TargetLowering::isLegalAddressingMode this makes `d[x] = pal[s[x]]`
// walk two pointers. Everything else is BasicTTIImpl, as before.
//
//===----------------------------------------------------------------------===//

#ifndef LLVM_LIB_TARGET_FR6809_FR6809TARGETTRANSFORMINFO_H
#define LLVM_LIB_TARGET_FR6809_FR6809TARGETTRANSFORMINFO_H

#include "FR6809TargetMachine.h"
#include "llvm/Analysis/TargetTransformInfo.h"
#include "llvm/CodeGen/BasicTTIImpl.h"
#include <tuple>

namespace llvm {

class FR6809TTIImpl final : public BasicTTIImplBase<FR6809TTIImpl> {
  using BaseT = BasicTTIImplBase<FR6809TTIImpl>;
  using TTI = TargetTransformInfo;
  friend BaseT;

  const FR6809Subtarget *ST;
  const FR6809TargetLowering *TLI;

  const FR6809Subtarget *getST() const { return ST; }
  const FR6809TargetLowering *getTLI() const { return TLI; }

public:
  explicit FR6809TTIImpl(const FR6809TargetMachine *TM, const Function &F)
      : BaseT(TM, F.getDataLayout()), ST(TM->getSubtargetImpl(F)),
        TLI(ST->getTargetLowering()) {}

  bool isLSRCostLess(const TTI::LSRCost &C1,
                     const TTI::LSRCost &C2) const override {
    unsigned R1 = C1.NumRegs + (C1.NumBaseAdds != 0);
    unsigned R2 = C2.NumRegs + (C2.NumBaseAdds != 0);
    return std::tie(C1.Insns, R1, C1.AddRecCost, C1.NumIVMuls, C1.NumBaseAdds,
                    C1.ScaleCost, C1.ImmCost, C1.SetupCost) <
           std::tie(C2.Insns, R2, C2.AddRecCost, C2.NumIVMuls, C2.NumBaseAdds,
                    C2.ScaleCost, C2.ImmCost, C2.SetupCost);
  }

  // A shift by a variable count is a loop, one turn per bit, and a product or a quotient mostly a call: not something to
  // compute on both sides of a condition and then choose from (2026-12-31).
  InstructionCost getArithmeticInstrCost(
      unsigned Opcode, Type *Ty, TTI::TargetCostKind CostKind,
      TTI::OperandValueInfo Op1Info = {TTI::OK_AnyValue, TTI::OP_None},
      TTI::OperandValueInfo Op2Info = {TTI::OK_AnyValue, TTI::OP_None},
      ArrayRef<const Value *> Args = {},
      const Instruction *CxtI = nullptr) const override {
    InstructionCost C = BaseT::getArithmeticInstrCost(Opcode, Ty, CostKind, Op1Info, Op2Info, Args, CxtI);
    if (CostKind == TTI::TCK_CodeSize || !Ty->isIntegerTy() || Op2Info.isConstant())
      return C;
    switch (Opcode) {
    case Instruction::Shl: case Instruction::LShr: case Instruction::AShr:
      return C + 8;
    case Instruction::Mul: case Instruction::UDiv: case Instruction::SDiv: case Instruction::URem: case Instruction::SRem:
      return Ty->getIntegerBitWidth() > 8 ? C + 8 : C;
    default:
      return C;
    }
  }
};

} // end namespace llvm

#endif
