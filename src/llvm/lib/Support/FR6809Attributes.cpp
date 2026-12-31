//===-- FR6809Attributes.cpp - FR6809 Attributes --------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "llvm/Support/FR6809Attributes.h"

using namespace llvm;
using namespace llvm::FR6809Attrs;

static constexpr TagNameItem TagData[] = {{TagISA, "Tag_ISA"},
                                          {TagCodeModel, "Tag_Code_Model"},
                                          {TagDataModel, "Tag_Data_Model"},
                                          {TagEnumSize, "Tag_Enum_Size"}};

constexpr TagNameMap FR6809AttributeTags{TagData};
const TagNameMap &llvm::FR6809Attrs::getFR6809AttributeTags() {
  return FR6809AttributeTags;
}
