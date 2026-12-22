hotvane_add_test(testbed_tests SERIAL
  SOURCES calibration_test.cpp report_test.cpp scenarios_test.cpp
  DEPS hotvane::testbed_core)

# Runs the real hotvane-testbed binary (`--scenario all --duration 5`, about 5 s) and validates its JSON.
hotvane_add_test(testbed_integration_tests
  SOURCES run_all_test.cpp
  DEPS hotvane::testbed_core
  LABELS integration)
if(TARGET testbed_integration_tests)
  add_dependencies(testbed_integration_tests hotvane-testbed)
  target_compile_definitions(testbed_integration_tests PRIVATE HOTVANE_TESTBED_EXE="$<TARGET_FILE:hotvane-testbed>")
endif()
