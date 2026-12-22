hotvane_require_zydis()
hotvane_add_library(disasm
  SOURCES disassembler.cpp module_bytes.cpp
  PUBLIC_DEPS hotvane::core hotvane::model
  PRIVATE_DEPS hotvane::zydis)
