//===-- FR6809NarrowCounters.cpp - 16-bit loop counters -------------------===//
//
// Pointers are 32 bits, so `int` counters are too, and loop strength reduction leaves loops that count 320 pixels in 32
// bits (seven instructions a trip and a two-word test). A loop phi that only feeds its own step and comparisons, and
// whose values are provably 0 .. 65535 everywhere, is rebuilt as an i16 (OpenTyrian, 2026-12-21). Runs right after LSR.
//===----------------------------------------------------------------------===//

#include "FR6809.h"
#include "llvm/Analysis/LoopInfo.h"
#include "llvm/Analysis/ScalarEvolution.h"
#include "llvm/Analysis/ScalarEvolutionExpressions.h"
#include "llvm/IR/Dominators.h"
#include "llvm/IR/IRBuilder.h"
#include "llvm/IR/Instructions.h"
#include "llvm/Pass.h"
#include "llvm/Support/CommandLine.h"
using namespace llvm;

static cl::opt<bool> NarrowCounters("fr6809-narrow-counters", cl::init(true), cl::Hidden,
                                    cl::desc("Count loops in 16 bits where the values fit"));

namespace {
struct FR6809NarrowCounters : public FunctionPass {
  static char ID;
  FR6809NarrowCounters() : FunctionPass(ID) {}
  StringRef getPassName() const override { return "FR6809 narrow loop counters"; }
  void getAnalysisUsage(AnalysisUsage &AU) const override {
    AU.addRequired<LoopInfoWrapperPass>();
    AU.addRequired<ScalarEvolutionWrapperPass>();
    AU.setPreservesCFG();
  }
  static bool fits(ScalarEvolution &SE, Value *V) {
    return SE.getUnsignedRangeMax(SE.getSCEV(V)).ule(0xFFFF);
  }
  bool runOnLoop(Loop *L, ScalarEvolution &SE) {
    BasicBlock *H = L->getHeader(), *Pre = L->getLoopPreheader(), *Latch = L->getLoopLatch();
    if (!Pre || !Latch)
      return false;
    bool Changed = false;
    for (PHINode &P : make_early_inc_range(H->phis())) {
      auto *Ty = dyn_cast<IntegerType>(P.getType());
      if (!Ty || Ty->getBitWidth() <= 16 || P.getNumIncomingValues() != 2)
        continue;
      auto *Inc = dyn_cast<BinaryOperator>(P.getIncomingValueForBlock(Latch));
      ConstantInt *Step = Inc && Inc->getOpcode() == Instruction::Add && Inc->getOperand(0) == &P
                              ? dyn_cast<ConstantInt>(Inc->getOperand(1)) : nullptr;
      if (!Step)
        continue;
      SmallVector<ICmpInst *, 4> Cmps;
      bool Ok = true;
      for (Value *V : {static_cast<Value *>(&P), static_cast<Value *>(Inc)})
        for (User *U : V->users()) {
          if (U == &P || U == Inc)
            continue;
          auto *C = dyn_cast<ICmpInst>(U);
          if (!C || !L->contains(C)) { Ok = false; break; }
          Value *O = C->getOperand(C->getOperand(0) == V ? 1 : 0);
          if (O != &P && O != Inc && !(L->isLoopInvariant(O) && fits(SE, O))) { Ok = false; break; }
          if (!is_contained(Cmps, C))
            Cmps.push_back(C);
        }
      if (!Ok || Cmps.empty() || !fits(SE, &P) || !fits(SE, Inc))
        continue;
      Type *I16 = Type::getInt16Ty(P.getContext());
      IRBuilder<> B(Pre->getTerminator());
      Value *Start = B.CreateTrunc(P.getIncomingValueForBlock(Pre), I16);
      B.SetInsertPoint(&P);
      PHINode *NP = B.CreatePHI(I16, 2, P.getName() + ".n");
      B.SetInsertPoint(Inc);
      Value *NI = B.CreateAdd(NP, ConstantInt::get(I16, Step->getValue().trunc(16)), Inc->getName() + ".n");
      NP->addIncoming(Start, Pre);
      NP->addIncoming(NI, Latch);
      for (ICmpInst *C : Cmps) {
        B.SetInsertPoint(Pre->getTerminator());
        Value *N[2];
        for (int I = 0; I < 2; ++I) {
          Value *O = C->getOperand(I);
          N[I] = O == &P ? NP : O == Inc ? NI : B.CreateTrunc(O, I16);
        }
        B.SetInsertPoint(C);
        // both sides are 0 .. 65535, so a signed comparison of the wide values is an unsigned one here
        Value *NC = B.CreateICmp(C->getUnsignedPredicate(), N[0], N[1], C->getName());
        SE.forgetValue(C);
        C->replaceAllUsesWith(NC);
        C->eraseFromParent();
      }
      SE.forgetValue(&P);
      Inc->replaceAllUsesWith(PoisonValue::get(Ty));       // (each uses the other)
      P.replaceAllUsesWith(PoisonValue::get(Ty));
      Inc->eraseFromParent();
      P.eraseFromParent();
      Changed = true;
    }
    return Changed;
  }
  bool runOnFunction(Function &F) override {
    if (!NarrowCounters || skipFunction(F))
      return false;
    auto &LI = getAnalysis<LoopInfoWrapperPass>().getLoopInfo();
    auto &SE = getAnalysis<ScalarEvolutionWrapperPass>().getSE();
    bool Changed = false;
    for (Loop *L : LI.getLoopsInPreorder())
      Changed |= runOnLoop(L, SE);
    return Changed;
  }
};
} // namespace
char FR6809NarrowCounters::ID = 0;
FunctionPass *llvm::createFR6809NarrowCountersPass() { return new FR6809NarrowCounters(); }
