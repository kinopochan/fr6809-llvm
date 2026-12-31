//===-- FR6809Attributes.h - FR6809 Attributes ------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===-----------------------------------------------------------------------===//
///
/// \file
/// This file contains enumerations for FR6809 ELF build attributes as
/// defined in the FR6809 ELF psABI specification.
///
/// FR6809 ELF psABI specification
///
/// https://www.ti.com/lit/pdf/slaa534
///
//===----------------------------------------------------------------------===//
#ifndef LLVM_SUPPORT_FR6809ATTRIBUTES_H
#define LLVM_SUPPORT_FR6809ATTRIBUTES_H

#include "llvm/Support/Compiler.h"
#include "llvm/Support/ELFAttributes.h"

namespace llvm {
namespace FR6809Attrs {

LLVM_ABI const TagNameMap &getFR6809AttributeTags();

enum AttrType : unsigned {
  // Attribute types in ELF/.FR6809.attributes.
  TagISA = 4,
  TagCodeModel = 6,
  TagDataModel = 8,
  TagEnumSize = 10
};

enum ISA { ISAFR6809 = 1, ISAFR6809X = 2 };
enum CodeModel { CMSmall = 1, CMLarge = 2 };
enum DataModel { DMSmall = 1, DMLarge = 2, DMRestricted = 3 };
enum EnumSize { ESSmall = 1, ESInteger = 2, ESDontCare = 3 };

} // namespace FR6809Attrs
} // namespace llvm

#endif
