# WP-62: CI report tool core. hotvane-report (apps/report) is a thin main() over report::run.
hotvane_add_library(report
  SOURCES analyze.cpp baseline.cpp markdown.cpp report_builder.cpp report_cli.cpp report_json.cpp symbol_setup.cpp
  PUBLIC_DEPS hotvane::core hotvane::model hotvane::analysis hotvane::symbols nlohmann_json::nlohmann_json)
