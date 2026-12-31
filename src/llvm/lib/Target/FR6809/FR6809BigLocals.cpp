//===-- FR6809BigLocals.cpp - Large local arrays off the 64 KB stack ------===//
//
// The hardware stack is in the 64 KB logical space (52 KB at most, usually a few pages), but a pointer is a 32-bit
// physical address. A local of 4 KB or more (OpenTyrian's JE_loadMap has a 64000-byte screen buffer) goes to a second
// stack in physical memory instead (2026-12-21):
//
//   entry:   top = __kx_bigsp; __kx_bigsp = top - size     (the locals are at top - size ...)
//   return:  __kx_bigsp = top
//
// __kx_bigsp (a pointer, growing down) is the program's: it sets where the region is. Recursion is fine. A longjmp
// out of such a function leaves the region in use unless setjmp / longjmp save and restore __kx_bigsp.
//===----------------------------------------------------------------------===//

#include "FR6809.h"
#include "llvm/IR/Function.h"
#include "llvm/IR/IRBuilder.h"
#include "llvm/IR/Instructions.h"
#include "llvm/IR/IntrinsicInst.h"
#include "llvm/IR/Module.h"
#include "llvm/Pass.h"
#include "llvm/Support/CommandLine.h"
using namespace llvm;

static cl::opt<unsigned> BigLocal("fr6809-big-local", cl::init(4096), cl::Hidden,
                                  cl::desc("Locals of this many bytes or more go to the physical second stack (0 = never)"));

namespace {
struct FR6809BigLocals : public FunctionPass {
  static char ID;
  FR6809BigLocals() : FunctionPass(ID) {}
  StringRef getPassName() const override { return "FR6809 big locals"; }
  bool runOnFunction(Function &F) override {
    if (!BigLocal || F.isDeclaration())
      return false;
    const DataLayout &DL = F.getDataLayout();
    SmallVector<std::pair<AllocaInst *, uint64_t>, 4> Big;
    uint64_t Total = 0;
    for (Instruction &I : F.getEntryBlock())
      if (auto *A = dyn_cast<AllocaInst>(&I))
        if (A->isStaticAlloca())
          if (auto Sz = A->getAllocationSize(DL))
            if (!Sz->isScalable() && Sz->getFixedValue() >= BigLocal) {
              uint64_t Al = std::max<uint64_t>(A->getAlign().value(), 2);
              Total = alignTo(Total, Al);
              Big.push_back({A, Total});
              Total += Sz->getFixedValue();
            }
    if (Big.empty())
      return false;
    Total = alignTo(Total, 4);
    Module &M = *F.getParent();
    LLVMContext &C = F.getContext();
    Type *PtrTy = PointerType::get(C, 0);
    GlobalVariable *SP = cast<GlobalVariable>(M.getOrInsertGlobal("__kx_bigsp", PtrTy));
    for (auto [A, Off] : Big)               // (lifetime markers want the alloca itself)
      for (User *U : make_early_inc_range(A->users()))
        if (auto *II = dyn_cast<IntrinsicInst>(U))
          if (II->isLifetimeStartOrEnd())
            II->eraseFromParent();
    // (insert before the first instruction that stays: the big allocas themselves go away)
    Instruction *At = &*F.getEntryBlock().getFirstInsertionPt();
    while (llvm::any_of(Big, [&](auto &P) { return P.first == At; }))
      At = At->getNextNode();
    IRBuilder<> IRB(At);
    Value *Top = IRB.CreateLoad(PtrTy, SP, "bigsp.top");
    Value *Base = IRB.CreateGEP(IRB.getInt8Ty(), Top, IRB.getInt32(-(int32_t)Total), "bigsp.base");
    IRB.CreateStore(Base, SP);
    for (auto [A, Off] : Big) {
      Value *P = IRB.CreateGEP(IRB.getInt8Ty(), Base, IRB.getInt32(Off), A->getName());
      A->replaceAllUsesWith(P);
      A->eraseFromParent();
    }
    for (BasicBlock &BB : F)
      if (auto *R = dyn_cast<ReturnInst>(BB.getTerminator()))
        new StoreInst(Top, SP, R->getIterator());
    return true;
  }
};
} // namespace
char FR6809BigLocals::ID = 0;
FunctionPass *llvm::createFR6809BigLocalsPass() { return new FR6809BigLocals(); }
