hotvane_add_test(agent_tests
  SOURCES agent_test.cpp agent_concurrency_test.cpp cli_test.cpp acceptance_test.cpp launch_agent_test.cpp
          inst_agent_test.cpp flight_recorder_test.cpp flight_hardening_test.cpp process_util.cpp remote_test.cpp remote_process_test.cpp live_agent_test.cpp
  DEPS hotvane::agent_core hotvane::cli_core hotvane::capture hotvane::control hotvane::trace hotvane::inst
       hotvane::model hotvane::analysis hotvane::symbols)

if(TARGET agent_tests)
  # The acceptance test launches the real executables.
  add_dependencies(agent_tests hotvane-agent hotvane-cli)
  target_compile_definitions(agent_tests PRIVATE HOTVANE_AGENT_EXE="$<TARGET_FILE:hotvane-agent>"
                                                 HOTVANE_CLI_EXE="$<TARGET_FILE:hotvane-cli>")
endif()
