# WP-13: launch / attach / child following through the real hotvane-cli and a real `hotvane-agent --backend etw`.
# Needs an elevated runner (the tests skip themselves otherwise).

# Process-tree helper (spins, spawns children, dumps its environment).
hotvane_add_executable(hotvane-test-spawner SOURCES spawner_main.cpp)

hotvane_add_test(launch_cli_windows_tests
  SOURCES launch_cli_test.cpp ../../unit/agent/process_util.cpp
  DEPS hotvane::capture hotvane::control hotvane::etlconvert hotvane::trace hotvane::core
       nlohmann_json::nlohmann_json
  LABELS windows)
target_compile_definitions(launch_cli_windows_tests PRIVATE
  HOTVANE_TESTBED_EXE="$<TARGET_FILE:hotvane-testbed>"
  HOTVANE_SPAWNER_EXE="$<TARGET_FILE:hotvane-test-spawner>"
  HOTVANE_AGENT_EXE="$<TARGET_FILE:hotvane-agent>"
  HOTVANE_CLI_EXE="$<TARGET_FILE:hotvane-cli>")
add_dependencies(launch_cli_windows_tests hotvane-testbed hotvane-test-spawner hotvane-agent hotvane-cli)
