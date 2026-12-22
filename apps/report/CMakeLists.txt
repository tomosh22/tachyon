# tachyon-report: CI report tool (WP-62). The logic lives in libs/report.
tachyon_add_executable(tachyon-report SOURCES main.cpp DEPS tachyon::report)
tachyon_product_executable(tachyon-report DESCRIPTION "Tachyon CI report")
