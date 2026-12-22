# WP-62: hotvane-report. The CLI tests drive report::run in-process and, for the exit codes, the real
# executable; the lock tests reuse the HandModel helpers of the analysis tests.
hotvane_add_test(report_tests
  SOURCES baseline_test.cpp markdown_test.cpp report_builder_test.cpp report_cli_test.cpp report_json_test.cpp
          symbol_setup_test.cpp
  DEPS hotvane::report hotvane::analysis hotvane::symbols hotvane::model hotvane::trace
       nlohmann_json::nlohmann_json)

if(TARGET report_tests)
  target_include_directories(report_tests PRIVATE ${PROJECT_SOURCE_DIR}/tests/unit/analysis)
  add_dependencies(report_tests hotvane-report tracegen)
  target_compile_definitions(report_tests PRIVATE
    HOTVANE_REPORT_SCHEMA="${PROJECT_SOURCE_DIR}/apps/report/report.schema.json"
    HOTVANE_REPORT_GOLDEN_DIR="${CMAKE_CURRENT_SOURCE_DIR}/golden"
    HOTVANE_REPORT_EXE="$<TARGET_FILE:hotvane-report>"
    HOTVANE_TRACEGEN_EXE="$<TARGET_FILE:tracegen>")
endif()
