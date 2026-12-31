add_llvm_component_library(LLVMFR6809Info
  FR6809TargetInfo.cpp

  LINK_COMPONENTS
  MC
  Support

  ADD_TO_COMPONENT
  FR6809
  )
