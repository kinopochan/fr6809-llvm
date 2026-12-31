//===-- FR6809AsmPrinter.cpp - FR6809 LLVM assembly writer ----------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This file contains a printer that converts from our internal representation
// of machine-dependent LLVM code to the FR6809 assembly language.
//
//===----------------------------------------------------------------------===//

#include "MCTargetDesc/FR6809InstPrinter.h"
#include "FR6809AsmPeephole.h"
#include "FR6809MCInstLower.h"
#include "FR6809TargetMachine.h"
#include "TargetInfo/FR6809TargetInfo.h"
#include "llvm/BinaryFormat/ELF.h"
#include "llvm/CodeGen/AsmPrinter.h"
#include "llvm/CodeGen/MachineConstantPool.h"
#include "llvm/CodeGen/MachineInstr.h"
#include "llvm/CodeGen/MachineJumpTableInfo.h"
#include "llvm/CodeGen/MachineModuleInfo.h"
#include "llvm/MC/MCExpr.h"
#include "llvm/IR/Function.h"
#include "llvm/IR/Mangler.h"
#include "llvm/MC/MCAsmInfo.h"
#include "llvm/MC/MCInst.h"
#include "llvm/MC/MCSectionELF.h"
#include "llvm/MC/MCStreamer.h"
#include "llvm/MC/MCSymbol.h"
#include "llvm/MC/TargetRegistry.h"
#include "llvm/Support/CommandLine.h"
#include "llvm/Support/Compiler.h"
#include "llvm/Support/raw_ostream.h"
using namespace llvm;

#define DEBUG_TYPE "asm-printer"

static cl::opt<bool> CleanLines("fr6809-clean-lines", cl::init(true), cl::Hidden,
                                cl::desc("Remove redundant loads and stores from the printed templates"));

namespace {
  class FR6809AsmPrinter : public AsmPrinter {
  public:
    FR6809AsmPrinter(TargetMachine &TM, std::unique_ptr<MCStreamer> Streamer)
        : AsmPrinter(TM, std::move(Streamer), ID) {}

    StringRef getPassName() const override { return "FR6809 Assembly Printer"; }

    bool runOnMachineFunction(MachineFunction &MF) override;

    void PrintSymbolOperand(const MachineOperand &MO, raw_ostream &O) override;
    void printOperand(const MachineInstr *MI, int OpNum, raw_ostream &O,
                      bool PrefixHash = true);
    void printSrcMemOperand(const MachineInstr *MI, int OpNum,
                            raw_ostream &O);
    bool PrintAsmOperand(const MachineInstr *MI, unsigned OpNo,
                         const char *ExtraCode, raw_ostream &O) override;
    bool PrintAsmMemoryOperand(const MachineInstr *MI, unsigned OpNo,
                               const char *ExtraCode, raw_ostream &O) override;
    void emitInstruction(const MachineInstr *MI) override;
    void emitBasicBlockEnd(const MachineBasicBlock &MBB) override {
      flush(llvm::none_of(MBB.successors(), [&](const MachineBasicBlock *S) { return readsFlags(*S); }));
      AsmPrinter::emitBasicBlockEnd(MBB);
    }
    // Does this block look at the condition codes it is entered with?
    bool readsFlags(const MachineBasicBlock &B) const {
      const TargetRegisterInfo *TRI = MF->getSubtarget().getRegisterInfo();
      for (const MachineInstr &I : B) {
        if (I.isMetaInstruction()) continue;
        if (I.isInlineAsm() || I.readsRegister(FR6809::CC, TRI)) return true;
        if (I.modifiesRegister(FR6809::CC, TRI)) return false;
      }
      return !B.succ_empty();
    }
    void emitInlineAsmStart() const override { flush(); }

    // The printed instructions of the current block, held back for FR6809CleanLines.
    mutable std::vector<std::string> Pending;
    std::unique_ptr<MCInstPrinter> Printer;
    void flush(bool FlagsDie = false) const {
      if (Pending.empty())
        return;
      std::string T = FR6809CleanLines(Pending, FlagsDie);
      Pending.clear();
      if (!T.empty())
        OutStreamer->emitRawText(T);
    }

    const MCExpr *lowerConstant(const Constant *CV,
                                const Constant *BaseCV = nullptr,
                                uint64_t Offset = 0) override;

    void EmitInterruptVectorSection(MachineFunction &ISR);

    static char ID;

  protected:
    void emitJumpTableEntry(const MachineJumpTableInfo &MJTI,
                            const MachineBasicBlock *MBB,
                            unsigned UID) const override;
  };
} // end of anonymous namespace

void FR6809AsmPrinter::PrintSymbolOperand(const MachineOperand &MO,
                                          raw_ostream &O) {
  uint64_t Offset = MO.getOffset();
  if (Offset)
    O << '(' << Offset << '+';

  getSymbol(MO.getGlobal())->print(O, MAI);

  if (Offset)
    O << ')';
}

void FR6809AsmPrinter::printOperand(const MachineInstr *MI, int OpNum,
                                    raw_ostream &O, bool PrefixHash) {
  const MachineOperand &MO = MI->getOperand(OpNum);
  switch (MO.getType()) {
  default: llvm_unreachable("Not implemented yet!");
  case MachineOperand::MO_Register:
    O << FR6809InstPrinter::getRegisterName(MO.getReg());
    return;
  case MachineOperand::MO_Immediate:
    if (PrefixHash)
      O << '#';
    O << MO.getImm();
    return;
  case MachineOperand::MO_MachineBasicBlock:
    MO.getMBB()->getSymbol()->print(O, MAI);
    return;
  case MachineOperand::MO_GlobalAddress: {
    // If the global address expression is a part of displacement field with a
    // register base, we should not emit any prefix symbol here, e.g.
    //   mov.w glb(r1), r2
    // Otherwise (!) fr6809-as will silently miscompile the output :(
    if (PrefixHash)
      O << '#';
    PrintSymbolOperand(MO, O);
    return;
  }
  }
}

void FR6809AsmPrinter::printSrcMemOperand(const MachineInstr *MI, int OpNum,
                                          raw_ostream &O) {
  const MachineOperand &Base = MI->getOperand(OpNum);
  const MachineOperand &Disp = MI->getOperand(OpNum+1);

  // Print displacement first.
  // A base-less (direct/extended) operand has base == $noreg: the disp is the
  // absolute address, printed with the '&' modifier.
  if (Disp.isImm() && Base.getReg() == FR6809::NoRegister)
    O << '&';
  printOperand(MI, OpNum + 1, O, /*PrefixHash=*/false);

  // Print register base field (n,S / n,U). $noreg (direct) and PC have no base.
  if (Base.getReg() != FR6809::NoRegister && Base.getReg() != FR6809::PC) {
    O << '(';
    printOperand(MI, OpNum, O);
    O << ')';
  }
}

/// PrintAsmOperand - Print out an operand for an inline asm expression.
///
bool FR6809AsmPrinter::PrintAsmOperand(const MachineInstr *MI, unsigned OpNo,
                                       const char *ExtraCode, raw_ostream &O) {
  // Does this asm operand have a single letter operand modifier?
  if (ExtraCode && ExtraCode[0])
    return AsmPrinter::PrintAsmOperand(MI, OpNo, ExtraCode, O);

  printOperand(MI, OpNo, O);
  return false;
}

bool FR6809AsmPrinter::PrintAsmMemoryOperand(const MachineInstr *MI,
                                             unsigned OpNo,
                                             const char *ExtraCode,
                                             raw_ostream &O) {
  if (ExtraCode && ExtraCode[0]) {
    return true; // Unknown modifier.
  }
  printSrcMemOperand(MI, OpNo, O);
  return false;
}

//===----------------------------------------------------------------------===//
void FR6809AsmPrinter::emitInstruction(const MachineInstr *MI) {
  FR6809_MC::verifyInstructionPredicates(MI->getOpcode(),
                                         getSubtargetInfo().getFeatureBits());

  FR6809MCInstLower MCInstLowering(OutContext, *this);

  MCInst TmpInst;
  MCInstLowering.Lower(MI, TmpInst);
  // x += constant / 16-bit value in place: only a carry touches the high word.
  if (MI->getOpcode() == FR6809::ADDvm32i &&
      MI->getOperand(0).getReg() == MI->getOperand(1).getReg()) {
    unsigned Lo = MI->getOperand(2).getImm() & 0xFFFF, B1 = MI->getOperand(3).getImm() & 0xFF,
             B0 = MI->getOperand(4).getImm() & 0xFF;
    if (Lo && B1 == B0 && (B0 == 0 || B0 == 0xFF)) {
      MCInst I;
      I.setOpcode(B0 ? FR6809::ADDvm32dn : FR6809::ADDvm32up);
      I.addOperand(TmpInst.getOperand(0));
      I.addOperand(TmpInst.getOperand(1));
      I.addOperand(MCOperand::createImm(B0 ? 0x10000 - Lo : Lo));
      TmpInst = I;
    }
  } else if (MI->getOpcode() == FR6809::ADDvm32z &&
             MI->getOperand(0).getReg() == MI->getOperand(1).getReg())
    TmpInst.setOpcode(FR6809::ADDvm32zup);
  if (CleanLines && OutStreamer->hasRawTextSupport() && TM.getOptLevel() != CodeGenOptLevel::None && !hasDebugInfo()) {
    if (!Printer)
      Printer.reset(TM.getTarget().createMCInstPrinter(TM.getTargetTriple(), 0, MAI, *TM.getMCInstrInfo(), TM.getMCRegisterInfo()));
    std::string T;
    raw_string_ostream O(T);
    Printer->printInst(&TmpInst, 0, "", getSubtargetInfo(), O);
    Pending.push_back(std::move(T));
    return;
  }
  EmitToStreamer(*OutStreamer, TmpInst);
}

// FR6809 jump tables hold 2-byte logical block addresses: the table travels
// with the code (resident link address, or the $9xxx code window for a far
// function) and BR_JT16 dispatches with `jmp [d,x]`. The default EK_BlockAddress
// emission uses the pointer size (4 bytes, since pointers are 32-bit physical);
// override it to a 2-byte entry (`.short` -> `fdb`).
void FR6809AsmPrinter::emitJumpTableEntry(const MachineJumpTableInfo &MJTI,
                                          const MachineBasicBlock *MBB,
                                          unsigned UID) const {
  const MCExpr *Value = MCSymbolRefExpr::create(MBB->getSymbol(), OutContext);
  OutStreamer->emitValue(Value, 2);
}

// A function pointer's value is its *physical* code entry (block<<12), never its
// logical/thunk address: in the all-far model every function is far, and an
// indirect call routes through __farcall_indirect, which decodes block + entry.
// At runtime SETptrPhys already materialises &fn as the driver-supplied absolute
// `__phys_<fn>` constant; a static initializer (a vtable / function-pointer
// table) must bake in the same value, so lower a Function reference to
// `__phys_<fn>` too. Data references are left to the default lowering (a resident
// symbol is identity-mapped, so its link address is already its physical value).
const MCExpr *FR6809AsmPrinter::lowerConstant(const Constant *CV,
                                              const Constant *BaseCV,
                                              uint64_t Offset) {
  if (const auto *F = dyn_cast<Function>(CV))
    return MCSymbolRefExpr::create(
        OutContext.getOrCreateSymbol(Twine("__phys_") + getSymbol(F)->getName()),
        OutContext);
  return AsmPrinter::lowerConstant(CV, BaseCV, Offset);
}

void FR6809AsmPrinter::EmitInterruptVectorSection(MachineFunction &ISR) {
  MCSection *Cur = OutStreamer->getCurrentSectionOnly();
  const auto *F = &ISR.getFunction();
  if (F->getCallingConv() != CallingConv::FR6809_INTR) {
    report_fatal_error("Functions with 'interrupt' attribute must have fr6809_intrcc CC");
  }
  StringRef IVIdx = F->getFnAttribute("interrupt").getValueAsString();
  MCSection *IV = OutStreamer->getContext().getELFSection(
    "__interrupt_vector_" + IVIdx,
    ELF::SHT_PROGBITS, ELF::SHF_ALLOC | ELF::SHF_EXECINSTR);
  OutStreamer->switchSection(IV);

  const MCSymbol *FunctionSymbol = getSymbol(F);
  OutStreamer->emitSymbolValue(FunctionSymbol, TM.getProgramPointerSize());
  OutStreamer->switchSection(Cur);
}

bool FR6809AsmPrinter::runOnMachineFunction(MachineFunction &MF) {
  // Emit separate section for an interrupt vector if ISR
  if (MF.getFunction().hasFnAttribute("interrupt")) {
    EmitInterruptVectorSection(MF);
  }

  SetupMachineFunction(MF);
  emitFunctionBody();
  return false;
}

char FR6809AsmPrinter::ID = 0;

INITIALIZE_PASS(FR6809AsmPrinter, "fr6809-asm-printer",
                "FR6809 Assembly Printer", false, false)

// Force static initialization.
extern "C" LLVM_ABI LLVM_EXTERNAL_VISIBILITY void
LLVMInitializeFR6809AsmPrinter() {
  RegisterAsmPrinter<FR6809AsmPrinter> X(getTheFR6809Target());
}
