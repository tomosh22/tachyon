hotvane_add_library(trace
  SOURCES huge_allocator.h string_table.cpp callstack_interner.cpp trace_writer.cpp trace_reader.cpp
  PUBLIC_DEPS hotvane::core
  PRIVATE_DEPS hotvane::zstd)
