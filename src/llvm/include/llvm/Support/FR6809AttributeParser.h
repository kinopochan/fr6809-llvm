//===-- FR6809AttributeParser.h - FR6809 Attribute Parser -------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
///
/// \file
/// This file contains support routines for parsing FR6809 ELF build attributes.
///
//===----------------------------------------------------------------------===//

#ifndef LLVM_SUPPORT_FR6809ATTRIBUTEPARSER_H
#define LLVM_SUPPORT_FR6809ATTRIBUTEPARSER_H

#include "llvm/Support/Compiler.h"
#include "llvm/Support/ELFAttrParserCompact.h"
#include "llvm/Support/FR6809Attributes.h"

namespace llvm {
class LLVM_ABI FR6809AttributeParser : public ELFCompactAttrParser {
  struct DisplayHandler {
    FR6809Attrs::AttrType Attribute;
    Error (FR6809AttributeParser::*Routine)(FR6809Attrs::AttrType);
  };
  static const std::array<DisplayHandler, 4> DisplayRoutines;

  Error parseISA(FR6809Attrs::AttrType Tag);
  Error parseCodeModel(FR6809Attrs::AttrType Tag);
  Error parseDataModel(FR6809Attrs::AttrType Tag);
  Error parseEnumSize(FR6809Attrs::AttrType Tag);

  Error handler(uint64_t Tag, bool &Handled) override;

public:
  FR6809AttributeParser(ScopedPrinter *SW)
      : ELFCompactAttrParser(SW, FR6809Attrs::getFR6809AttributeTags(),
                             "mspabi") {}
  FR6809AttributeParser()
      : ELFCompactAttrParser(FR6809Attrs::getFR6809AttributeTags(), "mspabi") {}
};
} // namespace llvm

#endif
