if(NOT HOTVANE_BUILD_VIEWER)
  return()
endif()

hotvane_add_perf_test(viewer_perf_tests SOURCES timeline_perf_test.cpp interaction_perf_test.cpp callgraph_perf_test.cpp functions_perf_test.cpp stats_perf_test.cpp inst_perf_test.cpp source_perf_test.cpp live_perf_test.cpp ../../unit/agent/process_util.cpp DEPS hotvane::viewer_core hotvane::analysis hotvane::agent_core hotvane::control hotvane::capture)

# WP-65b: the live perf test replays a fixture through an in-process Agent (the helpers of the viewer unit tests).
if(TARGET viewer_perf_tests AND TARGET hotvane-agent)
  add_dependencies(viewer_perf_tests hotvane-agent)
  target_compile_definitions(viewer_perf_tests PRIVATE HOTVANE_AGENT_EXE="$<TARGET_FILE:hotvane-agent>")
  target_include_directories(viewer_perf_tests PRIVATE ${PROJECT_SOURCE_DIR}/tests/unit)
endif()
