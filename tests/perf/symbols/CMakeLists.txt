hotvane_add_perf_test(symbols_perf_tests SOURCES symbol_resolve_perf_test.cpp
  DEPS hotvane::symbols hotvane::model hotvane::trace)

# DIA perf budget (WP-22): Windows only, uses the real msdia140 and the testbed + system DLL PDBs.
if(WIN32 AND HOTVANE_ENABLE_DIA)
  hotvane_add_perf_test(dia_perf_tests SOURCES dia_perf_test.cpp
    DEPS hotvane::symbols hotvane::etlconvert hotvane::model hotvane::trace)
  if(TARGET dia_perf_tests)
    target_compile_definitions(dia_perf_tests PRIVATE HOTVANE_TESTBED_EXE="$<TARGET_FILE:hotvane-testbed>")
    add_dependencies(dia_perf_tests hotvane-testbed)
    hotvane_copy_dia_dll(dia_perf_tests)
  endif()
endif()

# DWARF provider perf budget (WP-72): Linux + libdw, resolves RVAs of the testbed and libc.
if(HOTVANE_ENABLE_LIBDW)
  hotvane_add_perf_test(dwarf_perf_tests SOURCES dwarf_perf_test.cpp
    DEPS hotvane::symbols hotvane::model hotvane::trace)
  if(TARGET dwarf_perf_tests)
    target_compile_definitions(dwarf_perf_tests PRIVATE HOTVANE_TESTBED_EXE="$<TARGET_FILE:hotvane-testbed>")
    add_dependencies(dwarf_perf_tests hotvane-testbed)
  endif()
endif()
