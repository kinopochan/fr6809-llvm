//===-- FR6809AttributeParser.cpp - FR6809 Attribute Parser ---------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "llvm/Support/FR6809AttributeParser.h"
#include "llvm/ADT/ArrayRef.h"

using namespace llvm;
using namespace llvm::FR6809Attrs;

constexpr std::array<FR6809AttributeParser::DisplayHandler, 4>
    FR6809AttributeParser::DisplayRoutines{
        {{FR6809Attrs::TagISA, &FR6809AttributeParser::parseISA},
         {FR6809Attrs::TagCodeModel, &FR6809AttributeParser::parseCodeModel},
         {FR6809Attrs::TagDataModel, &FR6809AttributeParser::parseDataModel},
         {FR6809Attrs::TagEnumSize, &FR6809AttributeParser::parseEnumSize}}};

Error FR6809AttributeParser::parseISA(AttrType Tag) {
  static const char *const StringVals[] = {"None", "FR6809", "FR6809X"};
  return parseStringAttribute("ISA", Tag, ArrayRef(StringVals));
}

Error FR6809AttributeParser::parseCodeModel(AttrType Tag) {
  static const char *const StringVals[] = {"None", "Small", "Large"};
  return parseStringAttribute("Code Model", Tag, ArrayRef(StringVals));
}

Error FR6809AttributeParser::parseDataModel(AttrType Tag) {
  static const char *const StringVals[] = {"None", "Small", "Large",
                                           "Restricted"};
  return parseStringAttribute("Data Model", Tag, ArrayRef(StringVals));
}

Error FR6809AttributeParser::parseEnumSize(AttrType Tag) {
  static const char *const StringVals[] = {"None", "Small", "Integer",
                                           "Don't Care"};
  return parseStringAttribute("Enum Size", Tag, ArrayRef(StringVals));
}

Error FR6809AttributeParser::handler(uint64_t Tag, bool &Handled) {
  Handled = false;
  for (const DisplayHandler &Disp : DisplayRoutines) {
    if (uint64_t(Disp.Attribute) != Tag)
      continue;
    if (Error E = (this->*Disp.Routine)(static_cast<AttrType>(Tag)))
      return E;
    Handled = true;
    break;
  }
  return Error::success();
}
