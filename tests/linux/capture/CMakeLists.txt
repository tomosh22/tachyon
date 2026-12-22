# WP-70: real perf_event_open captures of the testbed (label linux_privileged). They skip themselves, with the
# reason, when the kernel refuses perf_event_open (unprivileged CI runner, container without CAP_PERFMON,
# kernel.perf_event_paranoid too high). To run them on a GitHub ubuntu runner:
#   sudo sysctl kernel.perf_event_paranoid=-1 && ctest --preset linux-release -L linux_privileged
hotvane_add_test(perf_capture_linux_tests
  SOURCES perf_capture_test.cpp
  DEPS hotvane::capture_linux_perf hotvane::capture hotvane::symbols hotvane::model hotvane::trace
  LABELS linux_privileged)
if(TARGET perf_capture_linux_tests)
  target_compile_definitions(perf_capture_linux_tests PRIVATE HOTVANE_TESTBED_EXE="$<TARGET_FILE:hotvane-testbed>")
  add_dependencies(perf_capture_linux_tests hotvane-testbed)
endif()

# WP-71: scheduler events (sched:sched_switch / sched_waking tracepoints, PERF_RECORD_SWITCH fallback) of the
# testbed `lock` and `spin` scenarios. The tracepoint tests skip, with the reason, without tracefs or tracepoint
# permission (the CI privileged step needs paranoid -1 and a mounted tracefs: it fails when any test skips); the
# fallback tests need only perf_event_open.
hotvane_add_test(sched_capture_linux_tests
  SOURCES sched_capture_test.cpp
  DEPS hotvane::capture_linux_perf hotvane::capture hotvane::analysis hotvane::model hotvane::trace
  LABELS linux_privileged)
if(TARGET sched_capture_linux_tests)
  target_compile_definitions(sched_capture_linux_tests PRIVATE HOTVANE_TESTBED_EXE="$<TARGET_FILE:hotvane-testbed>")
  add_dependencies(sched_capture_linux_tests hotvane-testbed)
endif()

# WP-73: the SDK's Unix socket transport against the real agent process (--backend perf) and the CLI: sampled
# data and the SDK's scopes in one trace, merged, no sidecar file. Skips like the tests above.
hotvane_add_test(sdk_socket_linux_tests
  SOURCES sdk_socket_test.cpp ../../unit/agent/process_util.cpp
  DEPS hotvane::capture_linux_perf hotvane::capture hotvane::control hotvane::inst hotvane::trace
       nlohmann_json::nlohmann_json
  LABELS linux_privileged)
if(TARGET sdk_socket_linux_tests)
  target_compile_definitions(sdk_socket_linux_tests PRIVATE HOTVANE_TESTBED_EXE="$<TARGET_FILE:hotvane-testbed>"
                                                            HOTVANE_AGENT_EXE="$<TARGET_FILE:hotvane-agent>"
                                                            HOTVANE_CLI_EXE="$<TARGET_FILE:hotvane-cli>")
  add_dependencies(sdk_socket_linux_tests hotvane-testbed hotvane-agent hotvane-cli)
endif()

# WP-60: the flight recorder end to end: the real agent (--backend perf) and `hotvane-cli capture --launch
# hotvane-testbed --scenario frames --instrument --flush-on-hitch --circular-mb 256`; every hitch trigger must
# produce a trace that has the hitch frame within the last 10 s. Skips like the tests above.
hotvane_add_test(flight_recorder_linux_tests
  SOURCES flight_recorder_test.cpp ../../unit/agent/process_util.cpp
  DEPS hotvane::capture_linux_perf hotvane::capture hotvane::control hotvane::inst hotvane::model hotvane::trace
       nlohmann_json::nlohmann_json
  LABELS linux_privileged)
if(TARGET flight_recorder_linux_tests)
  target_compile_definitions(flight_recorder_linux_tests PRIVATE HOTVANE_TESTBED_EXE="$<TARGET_FILE:hotvane-testbed>"
                                                                 HOTVANE_AGENT_EXE="$<TARGET_FILE:hotvane-agent>"
                                                                 HOTVANE_CLI_EXE="$<TARGET_FILE:hotvane-cli>")
  add_dependencies(flight_recorder_linux_tests hotvane-testbed hotvane-agent hotvane-cli)
endif()

# WP-65a: the live view's Linux acceptance (docs/specs/live.md section 5): the real agent (--backend perf), the
# testbed's spin scenario, the client library and a LiveModel. Latency, window, shares vs the final trace, flat
# memory, no live_gap. $HOTVANE_LIVE_ACCEPTANCE_SECONDS shortens the 60 s run. Skips like the tests above. SERIAL:
# latency and sample counts depend on free cores.
hotvane_add_test(live_capture_linux_tests SERIAL
  SOURCES live_capture_test.cpp ../../unit/agent/process_util.cpp
  DEPS hotvane::capture_linux_perf hotvane::capture hotvane::control hotvane::model hotvane::symbols
       hotvane::trace
  LABELS linux_privileged)
if(TARGET live_capture_linux_tests)
  target_compile_definitions(live_capture_linux_tests PRIVATE HOTVANE_TESTBED_EXE="$<TARGET_FILE:hotvane-testbed>"
                                                              HOTVANE_AGENT_EXE="$<TARGET_FILE:hotvane-agent>")
  add_dependencies(live_capture_linux_tests hotvane-testbed hotvane-agent)
endif()

# WP-66b: the converter's output is opened without following a link (no perf_event_open needed).
hotvane_add_test(perf_output_linux_tests
  SOURCES perf_output_test.cpp
  DEPS hotvane::capture_linux_perf hotvane::capture hotvane::trace)
