//===-- FR6809ELFObjectWriter.cpp - FR6809 ELF Writer ---------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "MCTargetDesc/FR6809FixupKinds.h"
#include "MCTargetDesc/FR6809MCTargetDesc.h"

#include "llvm/MC/MCELFObjectWriter.h"
#include "llvm/MC/MCFixup.h"
#include "llvm/MC/MCObjectWriter.h"
#include "llvm/MC/MCValue.h"
#include "llvm/Support/ErrorHandling.h"

using namespace llvm;

namespace {
class FR6809ELFObjectWriter : public MCELFObjectTargetWriter {
public:
  FR6809ELFObjectWriter(uint8_t OSABI)
    : MCELFObjectTargetWriter(false, OSABI, ELF::EM_FR6809,
                              /*HasRelocationAddend*/ true) {}

  ~FR6809ELFObjectWriter() override = default;

protected:
  unsigned getRelocType(const MCFixup &Fixup, const MCValue &,
                        bool IsPCRel) const override {
    // Translate fixup kind to ELF relocation type.
    switch (Fixup.getKind()) {
    case FK_Data_1:                   return ELF::R_FR6809_8;
    case FK_Data_2:                   return ELF::R_FR6809_16_BYTE;
    case FK_Data_4:                   return ELF::R_FR6809_32;
    case FR6809::fixup_32:            return ELF::R_FR6809_32;
    case FR6809::fixup_10_pcrel:      return ELF::R_FR6809_10_PCREL;
    case FR6809::fixup_16:            return ELF::R_FR6809_16;
    case FR6809::fixup_16_pcrel:      return ELF::R_FR6809_16_PCREL;
    case FR6809::fixup_16_byte:       return ELF::R_FR6809_16_BYTE;
    case FR6809::fixup_16_pcrel_byte: return ELF::R_FR6809_16_PCREL_BYTE;
    case FR6809::fixup_2x_pcrel:      return ELF::R_FR6809_2X_PCREL;
    case FR6809::fixup_rl_pcrel:      return ELF::R_FR6809_RL_PCREL;
    case FR6809::fixup_8:             return ELF::R_FR6809_8;
    case FR6809::fixup_sym_diff:      return ELF::R_FR6809_SYM_DIFF;
    default:
      llvm_unreachable("Invalid fixup kind");
    }
  }
};
} // end of anonymous namespace

std::unique_ptr<MCObjectTargetWriter>
llvm::createFR6809ELFObjectWriter(uint8_t OSABI) {
  return std::make_unique<FR6809ELFObjectWriter>(OSABI);
}
