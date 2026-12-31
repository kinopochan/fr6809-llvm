//===- FR6809.cpp ---------------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "ABIInfoImpl.h"
#include "TargetInfo.h"

using namespace clang;
using namespace clang::CodeGen;

//===----------------------------------------------------------------------===//
// FR6809 ABI Implementation: the default one, except for va_arg of a struct.
//===----------------------------------------------------------------------===//

namespace {

class FR6809ABIInfo : public DefaultABIInfo {
public:
  FR6809ABIInfo(CodeGenTypes &CGT) : DefaultABIInfo(CGT) {}

  // A byval copy in the argument area is 2-aligned whatever the type wants; where that is not enough the callee
  // makes an aligned copy for itself.
  ABIArgInfo classifyArg(QualType Ty) const {
    ABIArgInfo AI = classifyArgumentType(Ty);
    CharUnits Two = CharUnits::fromQuantity(2);
    if (AI.isIndirect() && AI.getIndirectByVal() && AI.getIndirectAlign() > Two)
      return ABIArgInfo::getIndirect(Two, AI.getIndirectAddrSpace(), /*ByVal=*/true, /*Realign=*/true);
    return AI;
  }

  void computeInfo(CGFunctionInfo &FI) const override {
    if (!getCXXABI().classifyReturnType(FI))
      FI.getReturnInfo() = classifyReturnType(FI.getReturnType());
    for (auto &I : FI.arguments())
      I.info = classifyArg(I.type);
  }

  // The caller copies a byval struct itself into the argument area (at least 2
  // bytes, 2-aligned: AnalyzeArguments' HandleByVal), but the default va_arg
  // reads a pointer to it from there (2026-12-20, gcc.c-torture 931004-2).
  RValue EmitVAArg(CodeGenFunction &CGF, Address VAListAddr, QualType Ty,
                   AggValueSlot Slot) const override {
    ABIArgInfo AI = classifyArg(Ty);
    if (!AI.isIndirect() || !AI.getIndirectByVal())
      return DefaultABIInfo::EmitVAArg(CGF, VAListAddr, Ty, Slot);
    CharUnits Two = CharUnits::fromQuantity(2);
    TypeInfoChars Info = getContext().getTypeInfoInChars(Ty);
    CharUnits Size = std::max(Info.Width, Two).alignTo(Two);
    llvm::Value *Cur = CGF.Builder.CreateLoad(VAListAddr, "argp.cur");
    llvm::Value *Next = CGF.Builder.CreateConstInBoundsGEP1_32(
        CGF.Int8Ty, Cur, Size.getQuantity(), "argp.next");
    CGF.Builder.CreateStore(Next, VAListAddr);
    return CGF.EmitLoadOfAnyValue(
        CGF.MakeAddrLValue(Address(Cur, CGF.ConvertTypeForMem(Ty), Two), Ty),
        Slot);
  }
};

class FR6809TargetCodeGenInfo : public TargetCodeGenInfo {
public:
  FR6809TargetCodeGenInfo(CodeGenTypes &CGT)
      : TargetCodeGenInfo(std::make_unique<FR6809ABIInfo>(CGT)) {}
};

} // namespace

std::unique_ptr<TargetCodeGenInfo>
CodeGen::createFR6809TargetCodeGenInfo(CodeGenModule &CGM) {
  return std::make_unique<FR6809TargetCodeGenInfo>(CGM.getTypes());
}
