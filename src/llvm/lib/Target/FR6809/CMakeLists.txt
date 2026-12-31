add_llvm_component_group(FR6809)

set(LLVM_TARGET_DEFINITIONS FR6809.td)

tablegen(LLVM FR6809GenAsmMatcher.inc -gen-asm-matcher)
tablegen(LLVM FR6809GenAsmWriter.inc -gen-asm-writer)
tablegen(LLVM FR6809GenCallingConv.inc -gen-callingconv)
tablegen(LLVM FR6809GenDAGISel.inc -gen-dag-isel)
tablegen(LLVM FR6809GenInstrInfo.inc -gen-instr-info)
tablegen(LLVM FR6809GenMCCodeEmitter.inc -gen-emitter)
tablegen(LLVM FR6809GenRegisterInfo.inc -gen-register-info)
tablegen(LLVM FR6809GenSDNodeInfo.inc -gen-sd-node-info)
tablegen(LLVM FR6809GenSubtargetInfo.inc -gen-subtarget)

add_public_tablegen_target(FR6809CommonTableGen)

add_llvm_target(FR6809CodeGen
  FR6809ISelDAGToDAG.cpp
  FR6809ISelLowering.cpp
  FR6809InstrInfo.cpp
  FR6809FrameLowering.cpp
  FR6809MachineFunctionInfo.cpp
  FR6809RegisterInfo.cpp
  FR6809SelectionDAGInfo.cpp
  FR6809Subtarget.cpp
  FR6809TargetMachine.cpp
  FR6809AsmPeephole.cpp
  FR6809AsmPrinter.cpp
  FR6809BigLocals.cpp
  FR6809MCInstLower.cpp
  FR6809NarrowCounters.cpp
  FR6809WindowReuse.cpp

  LINK_COMPONENTS
  Analysis
  AsmPrinter
  CodeGen
  CodeGenTypes
  Core
  MC
  FR6809Desc
  FR6809Info
  SelectionDAG
  Support
  Target
  TargetParser

  ADD_TO_COMPONENT
  FR6809
  )

add_subdirectory(MCTargetDesc)
add_subdirectory(TargetInfo)
add_subdirectory(AsmParser)
# Disassembler intentionally omitted: it still holds the MSP430-inherited decoder
# tables (dead register names) and is unused by the asm-only flow. Re-add when a
# real 6809 encoding/decoder layer is built.
