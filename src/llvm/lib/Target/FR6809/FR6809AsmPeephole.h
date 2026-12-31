//===-- FR6809AsmPeephole.h - Clean up the lines of one basic block -------===//
#ifndef LLVM_LIB_TARGET_FR6809_FR6809ASMPEEPHOLE_H
#define LLVM_LIB_TARGET_FR6809_FR6809ASMPEEPHOLE_H

#include "llvm/ADT/ArrayRef.h"
#include <string>

namespace llvm {
/// Insts = the printed instructions of one basic block, in order. Returns the lines to emit.
/// FlagsDie = no block after this one reads the condition codes it leaves.
std::string FR6809CleanLines(ArrayRef<std::string> Insts, bool FlagsDie);
}
#endif
