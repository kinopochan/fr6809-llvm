//===-- FR6809MCTargetDesc.cpp - FR6809 Target Descriptions ---------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This file provides FR6809 specific target descriptions.
//
//===----------------------------------------------------------------------===//

#include "FR6809MCTargetDesc.h"
#include "FR6809InstPrinter.h"
#include "FR6809MCAsmInfo.h"
#include "TargetInfo/FR6809TargetInfo.h"
#include "llvm/MC/MCDwarf.h"
#include "llvm/MC/MCInstrInfo.h"
#include "llvm/MC/MCRegisterInfo.h"
#include "llvm/MC/MCSubtargetInfo.h"
#include "llvm/MC/TargetRegistry.h"
#include "llvm/Support/Compiler.h"

using namespace llvm;

#define GET_INSTRINFO_MC_DESC
#define ENABLE_INSTR_PREDICATE_VERIFIER
#include "FR6809GenInstrInfo.inc"

#define GET_SUBTARGETINFO_MC_DESC
#include "FR6809GenSubtargetInfo.inc"

#define GET_REGINFO_MC_DESC
#include "FR6809GenRegisterInfo.inc"

static MCInstrInfo *createFR6809MCInstrInfo() {
  MCInstrInfo *X = new MCInstrInfo();
  InitFR6809MCInstrInfo(X);
  return X;
}

static MCRegisterInfo *createFR6809MCRegisterInfo(const Triple &TT) {
  MCRegisterInfo *X = new MCRegisterInfo();
  InitFR6809MCRegisterInfo(X, FR6809::PC);
  return X;
}

static MCAsmInfo *createFR6809MCAsmInfo(const MCRegisterInfo &MRI,
                                        const Triple &TT,
                                        const MCTargetOptions &Options) {
  MCAsmInfo *MAI = new FR6809MCAsmInfo(TT, Options);

  // Initialize initial frame state.
  int stackGrowth = -2;

  // Initial state of the frame pointer is sp+ptr_size.
  MCCFIInstruction Inst = MCCFIInstruction::cfiDefCfa(
      nullptr, MRI.getDwarfRegNum(FR6809::S, true), -stackGrowth);
  MAI->addInitialFrameState(Inst);

  // Add return address to move list
  MCCFIInstruction Inst2 = MCCFIInstruction::createOffset(
      nullptr, MRI.getDwarfRegNum(FR6809::PC, true), stackGrowth);
  MAI->addInitialFrameState(Inst2);

  return MAI;
}

static MCSubtargetInfo *
createFR6809MCSubtargetInfo(const Triple &TT, StringRef CPU, StringRef FS) {
  return createFR6809MCSubtargetInfoImpl(TT, CPU, /*TuneCPU*/ CPU, FS);
}

static MCInstPrinter *createFR6809MCInstPrinter(const Triple &T,
                                                unsigned SyntaxVariant,
                                                const MCAsmInfo &MAI,
                                                const MCInstrInfo &MII,
                                                const MCRegisterInfo &MRI) {
  if (SyntaxVariant == 0)
    return new FR6809InstPrinter(MAI, MII, MRI);
  return nullptr;
}

extern "C" LLVM_ABI LLVM_EXTERNAL_VISIBILITY void
LLVMInitializeFR6809TargetMC() {
  Target &T = getTheFR6809Target();

  TargetRegistry::RegisterMCAsmInfo(T, createFR6809MCAsmInfo);
  TargetRegistry::RegisterMCInstrInfo(T, createFR6809MCInstrInfo);
  TargetRegistry::RegisterMCRegInfo(T, createFR6809MCRegisterInfo);
  TargetRegistry::RegisterMCSubtargetInfo(T, createFR6809MCSubtargetInfo);
  TargetRegistry::RegisterMCInstPrinter(T, createFR6809MCInstPrinter);
  TargetRegistry::RegisterMCCodeEmitter(T, createFR6809MCCodeEmitter);
  TargetRegistry::RegisterMCAsmBackend(T, createFR6809MCAsmBackend);
  TargetRegistry::RegisterObjectTargetStreamer(
      T, createFR6809ObjectTargetStreamer);
}
