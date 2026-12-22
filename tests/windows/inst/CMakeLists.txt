# WP-52: real ETW capture of `hotvane-testbed --instrument` through a real hotvane-agent; scopes and samples must
# end up in one trace. Needs an elevated runner (the test skips itself otherwise).
hotvane_add_test(inst_windows_tests
  SOURCES ingest_windows_test.cpp ../../unit/agent/process_util.cpp
  DEPS hotvane::capture hotvane::control hotvane::etlconvert hotvane::trace hotvane::inst hotvane::core
       nlohmann_json::nlohmann_json
  LABELS windows)
target_compile_definitions(inst_windows_tests PRIVATE
  HOTVANE_TESTBED_EXE="$<TARGET_FILE:hotvane-testbed>"
  HOTVANE_AGENT_EXE="$<TARGET_FILE:hotvane-agent>"
  HOTVANE_CLI_EXE="$<TARGET_FILE:hotvane-cli>")
add_dependencies(inst_windows_tests hotvane-testbed hotvane-agent hotvane-cli)
