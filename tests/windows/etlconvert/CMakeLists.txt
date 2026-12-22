# Records a real kernel ETL of hotvane-testbed (needs an elevated runner; skips otherwise) and converts it.
hotvane_add_test(etlconvert_windows_tests
  SOURCES etlconvert_real_test.cpp
  DEPS hotvane::etlconvert hotvane::etlstat_core dbghelp
  LABELS windows)
target_compile_definitions(etlconvert_windows_tests PRIVATE HOTVANE_TESTBED_EXE="$<TARGET_FILE:hotvane-testbed>")
add_dependencies(etlconvert_windows_tests hotvane-testbed)
