add_llvm_component_library(LLVMFR6809AsmParser
  FR6809AsmParser.cpp

  LINK_COMPONENTS
  CodeGenTypes
  MC
  MCParser
  FR6809Desc
  FR6809Info
  Support

  ADD_TO_COMPONENT
  FR6809
  )
