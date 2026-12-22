# WP-63: exporter tests. The hand-model helpers are shared with the analysis tests.
hotvane_add_test(export_tests
  SOURCES json_writer_test.cpp speedscope_test.cpp chrome_trace_test.cpp
  DEPS hotvane::export hotvane::analysis hotvane::symbols hotvane::model hotvane::trace nlohmann_json::nlohmann_json)
if(TARGET export_tests)
  target_include_directories(export_tests PRIVATE ${PROJECT_SOURCE_DIR}/tests/unit/analysis)
endif()
