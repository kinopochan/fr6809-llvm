//===-- FR6809TargetMachine.cpp - Define TargetMachine for FR6809 ---------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// Top-level implementation for the FR6809 target.
//
//===----------------------------------------------------------------------===//

#include "FR6809TargetMachine.h"
#include "FR6809.h"
#include "FR6809MachineFunctionInfo.h"
#include "FR6809TargetTransformInfo.h"
#include "TargetInfo/FR6809TargetInfo.h"
#include "llvm/CodeGen/Passes.h"
#include "llvm/CodeGen/TargetLoweringObjectFileImpl.h"
#include "llvm/CodeGen/TargetPassConfig.h"
#include "llvm/MC/TargetRegistry.h"
#include "llvm/Support/Compiler.h"
#include <optional>
using namespace llvm;

extern "C" LLVM_ABI LLVM_EXTERNAL_VISIBILITY void LLVMInitializeFR6809Target() {
  // Register the target.
  RegisterTargetMachine<FR6809TargetMachine> X(getTheFR6809Target());
  PassRegistry &PR = *PassRegistry::getPassRegistry();
  initializeFR6809AsmPrinterPass(PR);
  initializeFR6809DAGToDAGISelLegacyPass(PR);
}

static Reloc::Model getEffectiveRelocModel(std::optional<Reloc::Model> RM) {
  return RM.value_or(Reloc::Static);
}

FR6809TargetMachine::FR6809TargetMachine(const Target &T, const Triple &TT,
                                         StringRef CPU, StringRef FS,
                                         const TargetOptions &Options,
                                         std::optional<Reloc::Model> RM,
                                         std::optional<CodeModel::Model> CM,
                                         CodeGenOptLevel OL, bool JIT)
    : CodeGenTargetMachineImpl(T, TT.computeDataLayout(), TT, CPU, FS, Options,
                               getEffectiveRelocModel(RM),
                               getEffectiveCodeModel(CM, CodeModel::Small), OL),
      TLOF(std::make_unique<TargetLoweringObjectFileELF>()),
      Subtarget(TT, std::string(CPU), std::string(FS), *this) {
  initAsmInfo();
}

FR6809TargetMachine::~FR6809TargetMachine() = default;

TargetTransformInfo
FR6809TargetMachine::getTargetTransformInfo(const Function &F) const {
  return TargetTransformInfo(std::make_unique<FR6809TTIImpl>(this, F));
}

namespace {
/// FR6809 Code Generator Pass Configuration Options.
class FR6809PassConfig : public TargetPassConfig {
public:
  FR6809PassConfig(FR6809TargetMachine &TM, PassManagerBase &PM)
    : TargetPassConfig(TM, PM) {}

  FR6809TargetMachine &getFR6809TargetMachine() const {
    return getTM<FR6809TargetMachine>();
  }

  void addIRPasses() override;
  bool addInstSelector() override;
  void addPreEmitPass() override;
};
} // namespace

TargetPassConfig *FR6809TargetMachine::createPassConfig(PassManagerBase &PM) {
  return new FR6809PassConfig(*this, PM);
}

MachineFunctionInfo *FR6809TargetMachine::createMachineFunctionInfo(
    BumpPtrAllocator &Allocator, const Function &F,
    const TargetSubtargetInfo *STI) const {
  return FR6809MachineFunctionInfo::create<FR6809MachineFunctionInfo>(Allocator,
                                                                      F, STI);
}

void FR6809PassConfig::addIRPasses() {
  addPass(createAtomicExpandLegacyPass());
  addPass(createFR6809BigLocalsPass());

  TargetPassConfig::addIRPasses();
  if (getOptLevel() != CodeGenOptLevel::None)
    addPass(createFR6809NarrowCountersPass());
}

bool FR6809PassConfig::addInstSelector() {
  // Install an instruction selector.
  addPass(createFR6809ISelDag(getFR6809TargetMachine(), getOptLevel()));
  return false;
}

void FR6809PassConfig::addPreEmitPass() {
  if (getOptLevel() != CodeGenOptLevel::None)
    addPass(createFR6809WindowReusePass());
}

// No pre-emit branch relaxation: every conditional/unconditional branch is
// already emitted long (lbcc/lbra, 16-bit relative, +-32 KB), which reaches
// anywhere in a realistic function in the 64 KB logical space. (The old pass
// was CC430 residue with a 10-bit word-offset range model that did not match
// the 6809.) A function larger than +-32 KB would overflow lbra and lwasm
// would report it; relaxing lbra to an absolute jmp can be added if that ever
// happens.
