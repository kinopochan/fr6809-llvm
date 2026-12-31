//===-- FR6809MCAsmInfo.h - FR6809 asm properties --------------*- C++ -*--===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This file contains the declaration of the FR6809MCAsmInfo class.
//
//===----------------------------------------------------------------------===//

#ifndef LLVM_LIB_TARGET_FR6809_MCTARGETDESC_FR6809MCASMINFO_H
#define LLVM_LIB_TARGET_FR6809_MCTARGETDESC_FR6809MCASMINFO_H

#include "llvm/MC/MCAsmInfoELF.h"

namespace llvm {
class Triple;

class FR6809MCAsmInfo : public MCAsmInfoELF {
  void anchor() override;

public:
  explicit FR6809MCAsmInfo(const Triple &TT, const MCTargetOptions &Options);
};

} // namespace llvm

#endif
