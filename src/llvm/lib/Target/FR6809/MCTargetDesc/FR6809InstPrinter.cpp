//===-- FR6809InstPrinter.cpp - Convert FR6809 MCInst to assembly syntax --===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This class prints an FR6809 MCInst to a .s file.
//
//===----------------------------------------------------------------------===//

#include "FR6809InstPrinter.h"
#include "FR6809.h"
#include "llvm/MC/MCAsmInfo.h"
#include "llvm/MC/MCExpr.h"
#include "llvm/MC/MCInst.h"
#include "llvm/MC/MCInstrInfo.h"
#include "llvm/MC/MCRegisterInfo.h"
#include "llvm/Support/ErrorHandling.h"
using namespace llvm;

#define DEBUG_TYPE "asm-printer"

// Include the auto-generated portion of the assembly writer.
#define PRINT_ALIAS_INSTR
#include "FR6809GenAsmWriter.inc"

void FR6809InstPrinter::printRegName(raw_ostream &O, MCRegister Reg) {
  O << getRegisterName(Reg);
}

void FR6809InstPrinter::printInst(const MCInst *MI, uint64_t Address,
                                  StringRef Annot, const MCSubtargetInfo &STI,
                                  raw_ostream &O) {
  if (!printAliasInstr(MI, Address, O))
    printInstruction(MI, Address, O);
  printAnnotation(O, Annot);
}

void FR6809InstPrinter::printPCRelImmOperand(const MCInst *MI, unsigned OpNo,
                                             raw_ostream &O) {
  const MCOperand &Op = MI->getOperand(OpNo);
  if (Op.isImm()) {
    int64_t Imm = Op.getImm() * 2 + 2;
    O << "$";
    if (Imm >= 0)
      O << '+';
    O << Imm;
  } else {
    assert(Op.isExpr() && "unknown pcrel immediate operand");
    MAI.printExpr(O, *Op.getExpr());
  }
}

void FR6809InstPrinter::printOperand(const MCInst *MI, unsigned OpNo,
                                     raw_ostream &O) {
  const MCOperand &Op = MI->getOperand(OpNo);
  if (Op.isReg()) {
    O << getRegisterName(Op.getReg());
  } else if (Op.isImm()) {
    O << '#' << Op.getImm();
  } else {
    assert(Op.isExpr() && "unknown operand kind in printOperand");
    O << '#';
    MAI.printExpr(O, *Op.getExpr());
  }
}

void FR6809InstPrinter::printPhysImm(const MCInst *MI, unsigned OpNo,
                                     raw_ostream &O) {
  const MCOperand &Op = MI->getOperand(OpNo);
  O << "#(";
  if (Op.isImm())
    O << Op.getImm();
  else {
    assert(Op.isExpr() && "unknown operand kind in printPhysImm");
    MAI.printExpr(O, *Op.getExpr());
  }
  O << ")";
}

void FR6809InstPrinter::printSrcMemOperand(const MCInst *MI, unsigned OpNo,
                                           raw_ostream &O) {
  const MCOperand &Base = MI->getOperand(OpNo);
  const MCOperand &Disp = MI->getOperand(OpNo+1);

  // 6809 addressing. A $noreg base = no base = extended (absolute) addressing:
  // print just the displacement. Any other base = indexed addressing:
  // `disp,reg` (e.g. a stack slot is `4,s`).
  if (Disp.isExpr())
    MAI.printExpr(O, *Disp.getExpr());
  else {
    assert(Disp.isImm() && "Expected immediate in displacement field");
    O << Disp.getImm();
  }

  if ((Base.getReg() != FR6809::NoRegister) &&
      (Base.getReg() != FR6809::PC))
    O << ',' << getRegisterName(Base.getReg());
}

void FR6809InstPrinter::printDPReg(const MCInst *MI, unsigned OpNo,
                                   raw_ostream &O) {
  // The imaginary register carries its direct-page byte address in its HW
  // encoding; emit it as a 6809 direct-page operand.
  MCRegister Reg = MI->getOperand(OpNo).getReg();
  O << "<" << MRI.getEncodingValue(Reg);
}

void FR6809InstPrinter::printSIMDLoc(const MCInst *MI, unsigned OpNo,
                                     raw_ostream &O) {
  MCRegister Reg = MI->getOperand(OpNo).getReg();
  O << (MRI.getEncodingValue(Reg) / 2);
}

void FR6809InstPrinter::printDPAddr(const MCInst *MI, unsigned OpNo,
                                    raw_ostream &O) {
  O << MRI.getEncodingValue(MI->getOperand(OpNo).getReg());
}

void FR6809InstPrinter::printPtrAddrImm(const MCInst *MI, unsigned OpNo,
                                        raw_ostream &O) {
  // A GR32 pointer carrier's HW encoding is its base direct-page byte address.
  // Emit it as an immediate so the deref helpers receive `ldx #dpaddr`.
  MCRegister Reg = MI->getOperand(OpNo).getReg();
  O << "#" << MRI.getEncodingValue(Reg);
}

void FR6809InstPrinter::printStackOffset(const MCInst *MI, unsigned OpNo,
                                         raw_ostream &O) {
  // A bare signed offset for indexed stack ops (`leas N,s`): no `#` prefix.
  O << MI->getOperand(OpNo).getImm();
}

void FR6809InstPrinter::printCallTarget(const MCInst *MI, unsigned OpNo,
                                        raw_ostream &O) {
  // jsr target = a bare symbol or absolute address (no `#` immediate prefix).
  const MCOperand &Op = MI->getOperand(OpNo);
  if (Op.isImm())
    O << Op.getImm();
  else {
    assert(Op.isExpr() && "unknown call target kind");
    MAI.printExpr(O, *Op.getExpr());
  }
}

void FR6809InstPrinter::printCCOperand(const MCInst *MI, unsigned OpNo,
                                       raw_ostream &O) {
  unsigned CC = MI->getOperand(OpNo).getImm();

  switch (CC) {
  default:
   llvm_unreachable("Unsupported CC code");
  case FR6809CC::COND_E:
   O << "eq";
   break;
  case FR6809CC::COND_NE:
   O << "ne";
   break;
  case FR6809CC::COND_HS:
   O << "hs";
   break;
  case FR6809CC::COND_LO:
   O << "lo";
   break;
  case FR6809CC::COND_GE:
   O << "ge";
   break;
  case FR6809CC::COND_L:
   O << "lt";
   break;
  case FR6809CC::COND_N:
   O << "mi";
   break;
  }
}
