# WP-52 integration tests: the instrumented testbed against the agent (mock backend) and the offline merge.
# WP-73: the Unix socket path of the SDK against a real agent process (Linux only).
set(HOTVANE_SDK_SOCKET_TEST "")
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  set(HOTVANE_SDK_SOCKET_TEST sdk_socket_linux_test.cpp socket_owner_linux_test.cpp)
endif()
hotvane_add_test(inst_integration_tests
  SOURCES testbed_ingest_test.cpp testbed_report_test.cpp flight_recorder_mock_test.cpp ../../unit/agent/process_util.cpp
          ${HOTVANE_SDK_SOCKET_TEST}
  DEPS hotvane::agent_core hotvane::cli_core hotvane::capture hotvane::control hotvane::trace hotvane::inst
       hotvane::testbed_core nlohmann_json::nlohmann_json
  LABELS integration)

if(TARGET inst_integration_tests)
  add_dependencies(inst_integration_tests hotvane-testbed hotvane-agent hotvane-cli)
  target_compile_definitions(inst_integration_tests PRIVATE HOTVANE_TESTBED_EXE="$<TARGET_FILE:hotvane-testbed>"
                                                            HOTVANE_AGENT_EXE="$<TARGET_FILE:hotvane-agent>"
                                                            HOTVANE_CLI_EXE="$<TARGET_FILE:hotvane-cli>")
endif()
