# WP-11: starts real ETW kernel sessions; needs an elevated runner (tests skip themselves otherwise).
hotvane_add_test(etw_capture_windows_tests
  SOURCES etw_capture_test.cpp
  DEPS hotvane::agent_core hotvane::capture hotvane::control hotvane::etlconvert hotvane::trace
  LABELS windows)
target_compile_definitions(etw_capture_windows_tests PRIVATE HOTVANE_TESTBED_EXE="$<TARGET_FILE:hotvane-testbed>")
add_dependencies(etw_capture_windows_tests hotvane-testbed)

# WP-65w: the ETW real-time live source against real kernel sessions: the live view's Windows acceptance through
# the real agent + client + LiveModel (latency, window, shares vs the final trace, no gap), live vs plain final
# traces, attach rundown, circular flush, hotvane-cli live. Needs an elevated runner (skips otherwise) and DIA
# (the shares are symbolised).
if(HOTVANE_ENABLE_DIA)
  hotvane_add_test(etw_live_windows_tests
    SOURCES live_etw_test.cpp ../../unit/agent/process_util.cpp
    DEPS hotvane::capture hotvane::control hotvane::etlconvert hotvane::model hotvane::symbols hotvane::trace
         hotvane::core nlohmann_json::nlohmann_json
    LABELS windows)
  if(TARGET etw_live_windows_tests)
    target_compile_definitions(etw_live_windows_tests PRIVATE
      HOTVANE_TESTBED_EXE="$<TARGET_FILE:hotvane-testbed>"
      HOTVANE_AGENT_EXE="$<TARGET_FILE:hotvane-agent>"
      HOTVANE_CLI_EXE="$<TARGET_FILE:hotvane-cli>")
    add_dependencies(etw_live_windows_tests hotvane-testbed hotvane-agent hotvane-cli)
    hotvane_copy_dia_dll(etw_live_windows_tests)
  endif()
endif()
