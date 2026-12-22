# WP-13: the full hotvane-cli command set. The in-process tests drive cli::run against an in-process agent with
# a scriptable backend; the end-to-end tests run the real hotvane-agent (--backend mock) and hotvane-cli.
hotvane_add_test(cli_tests
  SOURCES cli_commands_test.cpp cli_end_to_end_test.cpp live_command_test.cpp export_command_test.cpp merge_command_test.cpp doctor_test.cpp doctor_windows_test.cpp ../agent/process_util.cpp
  DEPS hotvane::agent_core hotvane::cli_core hotvane::capture hotvane::control hotvane::trace hotvane::inst
       nlohmann_json::nlohmann_json)

if(TARGET cli_tests)
  add_dependencies(cli_tests hotvane-agent hotvane-cli)
  target_compile_definitions(cli_tests PRIVATE HOTVANE_AGENT_EXE="$<TARGET_FILE:hotvane-agent>"
                                               HOTVANE_CLI_EXE="$<TARGET_FILE:hotvane-cli>")
endif()
