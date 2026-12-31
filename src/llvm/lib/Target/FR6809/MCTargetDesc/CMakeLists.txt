add_llvm_component_library(LLVMFR6809Desc
  FR6809AsmBackend.cpp
  FR6809ELFObjectWriter.cpp
  FR6809ELFStreamer.cpp
  FR6809InstPrinter.cpp
  FR6809MCAsmInfo.cpp
  FR6809MCCodeEmitter.cpp
  FR6809MCTargetDesc.cpp

  LINK_COMPONENTS
  MC
  FR6809Info
  Support

  ADD_TO_COMPONENT
  FR6809
  )
