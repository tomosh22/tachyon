if(NOT HOTVANE_BUILD_VIEWER)
  return()
endif()

# WP-65b: the viewer's Live mode against the real agent (--backend perf) and the testbed's spin scenario: the
# Live dialog, a Live document that follows the capture (latency, window, flat memory, symbols loaded once per
# module, shares vs the final trace). Skips, with the reason, without system-wide perf_event_open.
hotvane_add_test(live_viewer_linux_tests
  SOURCES live_viewer_test.cpp ../../unit/agent/process_util.cpp
  DEPS hotvane::viewer_core hotvane::capture_linux_perf hotvane::capture hotvane::control hotvane::model
       hotvane::symbols hotvane::trace
  LABELS linux_privileged)
if(TARGET live_viewer_linux_tests)
  target_compile_definitions(live_viewer_linux_tests PRIVATE HOTVANE_TESTBED_EXE="$<TARGET_FILE:hotvane-testbed>"
                                                             HOTVANE_AGENT_EXE="$<TARGET_FILE:hotvane-agent>")
  target_include_directories(live_viewer_linux_tests PRIVATE ${PROJECT_SOURCE_DIR}/tests/unit)
  add_dependencies(live_viewer_linux_tests hotvane-testbed hotvane-agent)
endif()
