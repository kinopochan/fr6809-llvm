//===-- FR6809RegisterInfo.cpp - FR6809 Register Information --------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This file contains the FR6809 implementation of the TargetRegisterInfo class.
//
//===----------------------------------------------------------------------===//

#include "FR6809RegisterInfo.h"
#include "FR6809TargetMachine.h"
#include "llvm/ADT/BitVector.h"
#include "llvm/CodeGen/MachineFrameInfo.h"
#include "llvm/CodeGen/MachineFunction.h"
#include "llvm/CodeGen/MachineInstrBuilder.h"
#include "llvm/IR/Function.h"
#include "llvm/Target/TargetMachine.h"
#include "llvm/Target/TargetOptions.h"

using namespace llvm;

#define DEBUG_TYPE "fr6809-reg-info"

#define GET_REGINFO_TARGET_DESC
#include "FR6809GenRegisterInfo.inc"

// FIXME: Provide proper call frame setup / destroy opcodes.
FR6809RegisterInfo::FR6809RegisterInfo()
  : FR6809GenRegisterInfo(FR6809::PC) {}

const MCPhysReg*
FR6809RegisterInfo::getCalleeSavedRegs(const MachineFunction *MF) const {
  const FR6809FrameLowering *TFI = getFrameLowering(*MF);
  // Callee-saved = R16..R31 (high half of the imaginary file) + Y (+ U unless
  // it is the frame pointer). See FR6809CallingConv.td. PEI saves the ones the
  // function actually uses via storeRegToStackSlot (ldd/std n,s for the
  // imaginary registers).
  return (TFI->hasFP(*MF) ? CSR_FP_SaveList : CSR_SaveList);
}

const uint32_t *
FR6809RegisterInfo::getCallPreservedMask(const MachineFunction &MF,
                                         CallingConv::ID) const {
  const FR6809FrameLowering *TFI = getFrameLowering(MF);
  return (TFI->hasFP(MF) ? CSR_FP_RegMask : CSR_RegMask);
}

BitVector FR6809RegisterInfo::getReservedRegs(const MachineFunction &MF) const {
  BitVector Reserved(getNumRegs());
  const FR6809FrameLowering *TFI = getFrameLowering(MF);

  // 6809 special registers that the allocator must not touch.
  Reserved.set(FR6809::PC);   // program counter
  Reserved.set(FR6809::S);    // hardware stack pointer
  Reserved.set(FR6809::DP);   // direct page
  Reserved.set(FR6809::CC);   // condition codes
  Reserved.set(FR6809::WIN);  // far-window MMR page-mapping state (phantom)

  // Mark frame pointer (U) as reserved if needed.
  if (TFI->hasFP(MF))
    Reserved.set(FR6809::U);

  return Reserved;
}

const TargetRegisterClass *
FR6809RegisterInfo::getPointerRegClass(unsigned Kind) const {
  return &FR6809::GR16RegClass;
}

bool
FR6809RegisterInfo::eliminateFrameIndex(MachineBasicBlock::iterator II,
                                        int SPAdj, unsigned FIOperandNum,
                                        RegScavenger *RS) const {
  assert(SPAdj == 0 && "Unexpected");

  MachineInstr &MI = *II;
  MachineBasicBlock &MBB = *MI.getParent();
  MachineFunction &MF = *MBB.getParent();
  const FR6809FrameLowering *TFI = getFrameLowering(MF);
  DebugLoc dl = MI.getDebugLoc();
  int FrameIndex = MI.getOperand(FIOperandNum).getIndex();

  unsigned BasePtr = (TFI->hasFP(MF) ? FR6809::U : FR6809::S);
  int Offset = MF.getFrameInfo().getObjectOffset(FrameIndex);

  // Skip the saved PC
  Offset += 2;

  if (!TFI->hasFP(MF))
    Offset += MF.getFrameInfo().getStackSize();
  else
    Offset += 2; // Skip the saved FP

  // Fold imm into offset
  Offset += MI.getOperand(FIOperandNum + 1).getImm();

  if (MI.getOpcode() == FR6809::ADDframe) {
    // "Load effective address" of a stack slot (&local). With no frame pointer
    // (the S-relative model, matching n,s slot access), this is a single 6809
    // `leax Offset,s` + `stx <dst>`, emitted by the LEAframe pseudo.
    const TargetInstrInfo &TII = *MF.getSubtarget().getInstrInfo();
    Register DstReg = MI.getOperand(0).getReg();
    if (BasePtr == FR6809::S) {
      BuildMI(MBB, II, dl, TII.get(FR6809::LEAframe), DstReg).addImm(Offset);
      MI.eraseFromParent();
      return true;
    }
    // Frame-pointer (U-relative) case, for hasFP=true (var-sized objects /
    // dynamic alloca): &local = `leax Offset,u; stx <dst>`, one 6809 indexed
    // load-effective-address -- the U analogue of LEAframe.
    BuildMI(MBB, II, dl, TII.get(FR6809::LEAframeU), DstReg).addImm(Offset);
    MI.eraseFromParent();
    return true;
  }

  // A spill / reload placed where CC is live has no CC def (keepCCForSlot in
  // FR6809InstrInfo.cpp): save CC around it. pshs moves S down by one byte, so
  // an S-relative slot is one byte further away inside the bracket.
  bool IsSlotMove = false;
  switch (MI.getOpcode()) {
  case FR6809::MOV8rm:  case FR6809::MOV8mr:
  case FR6809::MOV16rm: case FR6809::MOV16mr:
  case FR6809::MOV32rm: case FR6809::MOV32mr:
  case FR6809::MOV64rm: case FR6809::MOV64mr:
  case FR6809::MOV128rm: case FR6809::MOV128mr:
    IsSlotMove = true;
  }
  if (IsSlotMove && MI.findRegisterDefOperandIdx(FR6809::CC, this) < 0) {
    const TargetInstrInfo &TII = *MF.getSubtarget().getInstrInfo();
    BuildMI(MBB, II, dl, TII.get(FR6809::PSHScc));
    BuildMI(MBB, std::next(II), dl, TII.get(FR6809::PULScc));
    if (BasePtr == FR6809::S)
      Offset += 1;
  }

  MI.getOperand(FIOperandNum).ChangeToRegister(BasePtr, false);
  MI.getOperand(FIOperandNum + 1).ChangeToImmediate(Offset);
  return false;
}

Register FR6809RegisterInfo::getFrameRegister(const MachineFunction &MF) const {
  const FR6809FrameLowering *TFI = getFrameLowering(MF);
  return TFI->hasFP(MF) ? FR6809::U : FR6809::S;
}
