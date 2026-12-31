//===-- FR6809FrameLowering.cpp - FR6809 Frame Information ----------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This file contains the FR6809 implementation of TargetFrameLowering class.
//
//===----------------------------------------------------------------------===//

#include "FR6809FrameLowering.h"
#include "FR6809InstrInfo.h"
#include "FR6809MachineFunctionInfo.h"
#include "FR6809Subtarget.h"
#include "llvm/CodeGen/CFIInstBuilder.h"
#include "llvm/CodeGen/MachineFrameInfo.h"
#include "llvm/CodeGen/MachineFunction.h"
#include "llvm/CodeGen/MachineInstrBuilder.h"
#include "llvm/CodeGen/MachineModuleInfo.h"
#include "llvm/Target/TargetOptions.h"

using namespace llvm;

FR6809FrameLowering::FR6809FrameLowering(const FR6809Subtarget &STI)
    // StackRealignable = false (2026-12-18): S is only 2-aligned and the prologue never realigns it.
    // With the default (true) a v4f16 frame object kept its 8-byte alignment, so `&obj + 6` became
    // `&obj | 6` (known-zero low bits) -- wrong whenever the slot landed on a 2 mod 8 address
    // (doremi-kintex sw/smp: u.w[3] of a half4 union was written over u.w[2]). false clamps every
    // stack object to the 2-byte stack alignment.
    : TargetFrameLowering(TargetFrameLowering::StackGrowsDown, Align(2), -2,
                          Align(2), /*StackRealignable=*/false),
      STI(STI), TII(*STI.getInstrInfo()), TRI(STI.getRegisterInfo()) {}

bool FR6809FrameLowering::hasFPImpl(const MachineFunction &MF) const {
  const MachineFrameInfo &MFI = MF.getFrameInfo();

  // This VM never uses a dedicated frame pointer for ordinary frames: the stack
  // is the 6809 hardware S, locals are reached S-relative (n,s slots and `leax
  // off,s` for &local), so there is nothing for a frame pointer to stabilise.
  // We do not even honour -fno-omit-frame-pointer here (it would only buy a
  // slower S=U copy). The one case that genuinely needs a stable base is
  // variable-sized objects (dynamic alloca / VLAs): S moves at run time, so a
  // frame pointer (U) keeps the fixed locals addressable. The prologue then
  // saves/sets U (pshs u / tfr s,u) and locals are reached U-relative.
  return MFI.hasVarSizedObjects();
}

bool FR6809FrameLowering::hasReservedCallFrame(const MachineFunction &MF) const {
  return !MF.getFrameInfo().hasVarSizedObjects();
}

void FR6809FrameLowering::BuildCFI(MachineBasicBlock &MBB,
                                   MachineBasicBlock::iterator MBBI,
                                   const DebugLoc &DL,
                                   const MCCFIInstruction &CFIInst,
                                   MachineInstr::MIFlag Flag) const {
  MachineFunction &MF = *MBB.getParent();
  unsigned CFIIndex = MF.addFrameInst(CFIInst);
  BuildMI(MBB, MBBI, DL, TII.get(TargetOpcode::CFI_INSTRUCTION))
      .addCFIIndex(CFIIndex)
      .setMIFlag(Flag);
}

void FR6809FrameLowering::emitCalleeSavedFrameMoves(
    MachineBasicBlock &MBB, MachineBasicBlock::iterator MBBI,
    const DebugLoc &DL, bool IsPrologue) const {
  MachineFunction &MF = *MBB.getParent();
  MachineFrameInfo &MFI = MF.getFrameInfo();
  const MCRegisterInfo *MRI = MF.getContext().getRegisterInfo();

  // Add callee saved registers to move list.
  const std::vector<CalleeSavedInfo> &CSI = MFI.getCalleeSavedInfo();

  // Calculate offsets.
  for (const CalleeSavedInfo &I : CSI) {
    int64_t Offset = MFI.getObjectOffset(I.getFrameIdx());
    MCRegister Reg = I.getReg();
    unsigned DwarfReg = MRI->getDwarfRegNum(Reg, true);

    if (IsPrologue) {
      BuildCFI(MBB, MBBI, DL,
               MCCFIInstruction::createOffset(nullptr, DwarfReg, Offset));
    } else {
      BuildCFI(MBB, MBBI, DL,
               MCCFIInstruction::createRestore(nullptr, DwarfReg));
    }
  }
}

bool FR6809FrameLowering::enableShrinkWrapping(const MachineFunction &MF) const {
  return !hasFP(MF) && !MF.getFunction().hasFnAttribute("interrupt");
}
// The saves and restores go through D and change the condition codes.
bool FR6809FrameLowering::canUseAsPrologue(const MachineBasicBlock &MBB) const {
  return !MBB.isLiveIn(FR6809::CC);
}
bool FR6809FrameLowering::canUseAsEpilogue(const MachineBasicBlock &MBB) const {
  if (MBB.isReturnBlock())
    return true;
  for (const MachineInstr &MI : MBB.terminators())
    if (MI.readsRegister(FR6809::CC, TRI) || MI.isIndirectBranch())
      return false;
  return llvm::none_of(MBB.successors(), [](const MachineBasicBlock *S) { return S->isLiveIn(FR6809::CC); });
}

void FR6809FrameLowering::emitPrologue(MachineFunction &MF,
                                       MachineBasicBlock &MBB) const {
  MachineFrameInfo &MFI = MF.getFrameInfo();
  FR6809MachineFunctionInfo *FR6809FI = MF.getInfo<FR6809MachineFunctionInfo>();
  const FR6809InstrInfo &TII =
      *static_cast<const FR6809InstrInfo *>(MF.getSubtarget().getInstrInfo());

  MachineBasicBlock::iterator MBBI = MBB.begin();
  DebugLoc DL = MBBI != MBB.end() ? MBBI->getDebugLoc() : DebugLoc();

  // Get the number of bytes to allocate from the FrameInfo.
  uint64_t StackSize = MFI.getStackSize();
  int stackGrowth = -2;

  // S is 16 bits and a program has 52 KB of stack at the very most. A larger frame used to wrap round silently
  // (`leas -80760,s`; 2026-12-20, gcc.c-torture 920410-1).
  if (StackSize > 0xD000)
    MF.getFunction().getContext().emitError("stack frame of '" + MF.getName() + "' is " + Twine(StackSize) +
                                            " bytes; the stack is 52 KB at most");

  uint64_t NumBytes = 0;
  if (hasFP(MF)) {
    // Calculate required stack adjustment
    uint64_t FrameSize = StackSize - 2;
    NumBytes = FrameSize - FR6809FI->getCalleeSavedFrameSize();

    // Get the offset of the stack slot for the EBP register... which is
    // guaranteed to be the last slot by processFunctionBeforeFrameFinalized.
    // Update the frame offset adjustment.
    MFI.setOffsetAdjustment(-NumBytes);

    // Save the caller's frame pointer (pshs u).
    BuildMI(MBB, MBBI, DL, TII.get(FR6809::PSHSu))
        .setMIFlag(MachineInstr::FrameSetup);

    // Mark the place where FP was saved.
    // Define the current CFA rule to use the provided offset.
    BuildCFI(MBB, MBBI, DL,
             MCCFIInstruction::cfiDefCfaOffset(nullptr, -2 * stackGrowth),
             MachineInstr::FrameSetup);

    // Change the rule for the FramePtr to be an "offset" rule.
    unsigned DwarfFramePtr = TRI->getDwarfRegNum(FR6809::U, true);
    BuildCFI(
        MBB, MBBI, DL,
        MCCFIInstruction::createOffset(nullptr, DwarfFramePtr, 2 * stackGrowth),
        MachineInstr::FrameSetup);

    // Update FP with the new base value (tfr s,u).
    BuildMI(MBB, MBBI, DL, TII.get(FR6809::TFRSU))
        .setMIFlag(MachineInstr::FrameSetup);

    // Mark effective beginning of when frame pointer becomes valid.
    // Define the current CFA to use the FP register.
    BuildCFI(MBB, MBBI, DL,
             MCCFIInstruction::createDefCfaRegister(nullptr, DwarfFramePtr),
             MachineInstr::FrameSetup);

    // Mark the FramePtr as live-in in every block except the entry.
    for (MachineBasicBlock &MBBJ : llvm::drop_begin(MF))
      MBBJ.addLiveIn(FR6809::U);
  } else
    NumBytes = StackSize - FR6809FI->getCalleeSavedFrameSize();

  // Skip the callee-saved push instructions.
  int StackOffset = 2 * stackGrowth;
  while (MBBI != MBB.end() && MBBI->getFlag(MachineInstr::FrameSetup) &&
         (MBBI->getOpcode() == FR6809::PSHSu)) {
    ++MBBI;

    if (!hasFP(MF)) {
      // Mark callee-saved push instruction.
      // Define the current CFA rule to use the provided offset.
      assert(StackSize && "Expected stack frame");
      BuildCFI(MBB, MBBI, DL,
               MCCFIInstruction::cfiDefCfaOffset(nullptr, -StackOffset),
               MachineInstr::FrameSetup);
      StackOffset += stackGrowth;
    }
  }

  if (MBBI != MBB.end())
    DL = MBBI->getDebugLoc();

  if (NumBytes) { // adjust stack pointer: SP -= numbytes
    // If there is an SUB16ri of SP immediately before this instruction, merge
    // the two.
    //NumBytes -= mergeSPUpdates(MBB, MBBI, true);
    // If there is an ADD16ri or SUB16ri of SP immediately after this
    // instruction, merge the two instructions.
    // mergeSPUpdatesDown(MBB, MBBI, &NumBytes);

    if (NumBytes) {
      // Allocate the frame: leas -NumBytes,s
      BuildMI(MBB, MBBI, DL, TII.get(FR6809::LEASi))
          .addImm(-(int64_t)NumBytes)
          .setMIFlag(MachineInstr::FrameSetup);
    }
    if (!hasFP(MF)) {
      // Adjust the previous CFA value if CFA was not redefined by FP
      BuildCFI(
          MBB, MBBI, DL,
          MCCFIInstruction::cfiDefCfaOffset(nullptr, StackSize - stackGrowth),
          MachineInstr::FrameSetup);
    }
  }

  emitCalleeSavedFrameMoves(MBB, MBBI, DL, true);
}

void FR6809FrameLowering::emitEpilogue(MachineFunction &MF,
                                       MachineBasicBlock &MBB) const {
  const MachineFrameInfo &MFI = MF.getFrameInfo();
  FR6809MachineFunctionInfo *FR6809FI = MF.getInfo<FR6809MachineFunctionInfo>();
  const FR6809InstrInfo &TII =
      *static_cast<const FR6809InstrInfo *>(MF.getSubtarget().getInstrInfo());

  // (not always a returning block: enableShrinkWrapping)
  MachineBasicBlock::iterator MBBI = MBB.getFirstTerminator();
  DebugLoc DL = MBB.findDebugLoc(MBBI);

  // Get the number of bytes to allocate from the FrameInfo
  uint64_t StackSize = MFI.getStackSize();
  unsigned CSSize = FR6809FI->getCalleeSavedFrameSize();
  uint64_t NumBytes = 0;

  MachineBasicBlock::iterator AfterPop = MBBI;
  if (hasFP(MF)) {
    // Calculate required stack adjustment
    uint64_t FrameSize = StackSize - 2;
    NumBytes = FrameSize - CSSize;

    // Restore the caller's frame pointer (puls u).
    BuildMI(MBB, MBBI, DL, TII.get(FR6809::PULSu))
        .setMIFlag(MachineInstr::FrameDestroy);
    unsigned DwarfStackPtr = TRI->getDwarfRegNum(FR6809::S, true);
    BuildCFI(MBB, MBBI, DL,
             MCCFIInstruction::cfiDefCfa(nullptr, DwarfStackPtr, 2),
             MachineInstr::FrameDestroy);
    --MBBI;
    if (!MBB.succ_empty() && !MBB.isReturnBlock()) {
      unsigned DwarfFramePtr = TRI->getDwarfRegNum(FR6809::U, true);
      BuildCFI(MBB, AfterPop, DL,
               MCCFIInstruction::createRestore(nullptr, DwarfFramePtr),
               MachineInstr::FrameDestroy);
      --MBBI;
      --AfterPop;
    }
  } else
    NumBytes = StackSize - CSSize;

  // Skip the callee-saved pop instructions.
  MachineBasicBlock::iterator FirstCSPop = MBBI;
  while (MBBI != MBB.begin()) {
    MachineBasicBlock::iterator PI = std::prev(MBBI);
    unsigned Opc = PI->getOpcode();
    if ((Opc != FR6809::PULSu || !PI->getFlag(MachineInstr::FrameDestroy)) &&
        !PI->isTerminator())
      break;
    FirstCSPop = PI;
    --MBBI;
  }
  MBBI = FirstCSPop;

  DL = MBB.findDebugLoc(MBBI);

  // If there is an ADD16ri or SUB16ri of SP immediately before this
  // instruction, merge the two instructions.
  //if (NumBytes || MFI.hasVarSizedObjects())
  //  mergeSPUpdatesUp(MBB, MBBI, StackPtr, &NumBytes);

  if (MFI.hasVarSizedObjects()) {
    // Tear down the dynamic frame: S = U (tfr u,s), then drop the saved
    // callee-saved area (leas CSSize,s) if any.
    BuildMI(MBB, MBBI, DL, TII.get(FR6809::TFRUS))
        .setMIFlag(MachineInstr::FrameDestroy);
    if (CSSize)
      BuildMI(MBB, MBBI, DL, TII.get(FR6809::LEASi))
          .addImm((int64_t)CSSize)
          .setMIFlag(MachineInstr::FrameDestroy);
  } else {
    // adjust stack pointer back: leas NumBytes,s
    if (NumBytes) {
      BuildMI(MBB, MBBI, DL, TII.get(FR6809::LEASi))
          .addImm(NumBytes)
          .setMIFlag(MachineInstr::FrameDestroy);

      if (!hasFP(MF)) {
        // Adjust CFA value if it was defined by SP
        BuildCFI(MBB, MBBI, DL,
                 MCCFIInstruction::cfiDefCfaOffset(nullptr, CSSize + 2),
                 MachineInstr::FrameDestroy);
      }
    }
  }

  if (!hasFP(MF)) {
    MBBI = FirstCSPop;
    int64_t Offset = -(int64_t)CSSize - 2;
    // Mark callee-saved pop instruction.
    // Define the current CFA rule to use the provided offset.
    while (MBBI != MBB.end()) {
      MachineBasicBlock::iterator PI = MBBI;
      unsigned Opc = PI->getOpcode();
      ++MBBI;
      if (Opc == FR6809::PULSu) {
        Offset += 2;
        BuildCFI(MBB, MBBI, DL,
                 MCCFIInstruction::cfiDefCfaOffset(nullptr, -Offset),
                 MachineInstr::FrameDestroy);
      }
    }
  }
  emitCalleeSavedFrameMoves(MBB, AfterPop, DL, false);
}

// FIXME: Can we eleminate these in favour of generic code?
bool FR6809FrameLowering::spillCalleeSavedRegisters(
    MachineBasicBlock &MBB, MachineBasicBlock::iterator MI,
    ArrayRef<CalleeSavedInfo> CSI, const TargetRegisterInfo *TRI) const {
  // Return false so PEI saves the callee-saved registers with the generic
  // storeRegToStackSlot path. The callee-saved imaginary registers (R16..R31)
  // are DP memory, not real registers -- they cannot be pshs'd; the generic
  // path spills them to stack slots via ldd/std n,s. (The real Y/U would need
  // pshs, but the VM never allocates them as values, so they never appear.)
  return false;
}

bool FR6809FrameLowering::restoreCalleeSavedRegisters(
    MachineBasicBlock &MBB, MachineBasicBlock::iterator MI,
    MutableArrayRef<CalleeSavedInfo> CSI, const TargetRegisterInfo *TRI) const {
  // See spillCalleeSavedRegisters: let PEI restore via loadRegFromStackSlot.
  return false;
}

MachineBasicBlock::iterator FR6809FrameLowering::eliminateCallFramePseudoInstr(
    MachineFunction &MF, MachineBasicBlock &MBB,
    MachineBasicBlock::iterator I) const {
  const FR6809InstrInfo &TII =
      *static_cast<const FR6809InstrInfo *>(MF.getSubtarget().getInstrInfo());
  if (!hasReservedCallFrame(MF)) {
    // If the stack pointer can be changed after prologue, turn the
    // adjcallstackup instruction into a 'sub SP, <amt>' and the
    // adjcallstackdown instruction into 'add SP, <amt>'
    // TODO: consider using push / pop instead of sub + store / add
    MachineInstr &Old = *I;
    uint64_t Amount = TII.getFrameSize(Old);
    if (Amount != 0) {
      // We need to keep the stack aligned properly.  To do this, we round the
      // amount of space needed for the outgoing arguments up to the next
      // alignment boundary.
      Amount = alignTo(Amount, getStackAlign());

      // 6809 adjusts S with leas: reserve outgoing-arg space before the call
      // (leas -amt,s) and reclaim it after (leas amt,s).
      MachineInstr *New = nullptr;
      if (Old.getOpcode() == TII.getCallFrameSetupOpcode()) {
        New = BuildMI(MF, Old.getDebugLoc(), TII.get(FR6809::LEASi))
                  .addImm(-(int64_t)Amount);
      } else {
        assert(Old.getOpcode() == TII.getCallFrameDestroyOpcode());
        // factor out the amount the callee already popped.
        Amount -= TII.getFramePoppedByCallee(Old);
        if (Amount)
          New = BuildMI(MF, Old.getDebugLoc(), TII.get(FR6809::LEASi))
                    .addImm((int64_t)Amount);
      }

      if (New)
        // Replace the pseudo instruction with a new instruction...
        MBB.insert(I, New);
    }
  } else if (I->getOpcode() == TII.getCallFrameDestroyOpcode()) {
    // If we are performing frame pointer elimination and if the callee pops
    // something off the stack pointer, add it back.
    if (uint64_t CalleeAmt = TII.getFramePoppedByCallee(*I)) {
      MachineInstr &Old = *I;
      MachineInstr *New =
          BuildMI(MF, Old.getDebugLoc(), TII.get(FR6809::LEASi))
              .addImm(-(int64_t)CalleeAmt);
      if (!hasFP(MF)) {
        CFIInstBuilder(MBB, I, MachineInstr::NoFlags)
            .buildAdjustCFAOffset(CalleeAmt);
      }
      MBB.insert(I, New);
    }
  }

  return MBB.erase(I);
}

void
FR6809FrameLowering::processFunctionBeforeFrameFinalized(MachineFunction &MF,
                                                         RegScavenger *) const {
  // Create a frame entry for the FP register that must be saved.
  if (hasFP(MF)) {
    int FrameIdx = MF.getFrameInfo().CreateFixedObject(2, -4, true);
    (void)FrameIdx;
    assert(FrameIdx == MF.getFrameInfo().getObjectIndexBegin() &&
           "Slot for FP register must be last in order to be found!");
  }
}
