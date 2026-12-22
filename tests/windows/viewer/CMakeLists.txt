if(NOT HOTVANE_BUILD_VIEWER)
  return()
endif()

# The Source panel on the real DIA provider (WP-45): hot_a of the testbed renders its source file from the
# checkout. Skipped entirely when DIA is disabled.
if(HOTVANE_ENABLE_DIA AND TARGET hotvane-testbed)
  hotvane_add_test(viewer_source_windows_tests
    SOURCES source_dia_test.cpp
    DEPS hotvane::viewer_core hotvane::symbols hotvane::etlconvert hotvane::trace hotvane::disasm
    LABELS windows)
  if(TARGET viewer_source_windows_tests)
    target_compile_definitions(viewer_source_windows_tests PRIVATE
      HOTVANE_TESTBED_EXE="$<TARGET_FILE:hotvane-testbed>"
      HOTVANE_TESTBED_SCENARIOS_CPP="${PROJECT_SOURCE_DIR}/apps/testbed/testbed/scenarios.cpp")
    add_dependencies(viewer_source_windows_tests hotvane-testbed)
    hotvane_copy_dia_dll(viewer_source_windows_tests)
  endif()
endif()
