add_llvm_component_library(LLVMFR6809Disassembler
  FR6809Disassembler.cpp

  LINK_COMPONENTS
  MCDisassembler
  MC
  FR6809Info
  Support

  ADD_TO_COMPONENT
  FR6809
  )
