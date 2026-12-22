# hotvane-report: CI report tool (WP-62). The logic lives in libs/report.
hotvane_add_executable(hotvane-report SOURCES main.cpp DEPS hotvane::report)
hotvane_product_executable(hotvane-report DESCRIPTION "Hotvane CI report")
