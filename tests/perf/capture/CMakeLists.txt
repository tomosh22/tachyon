# WP-70 perf budget: perf spool conversion (Linux only).
if(TARGET hotvane::capture_linux_perf)
  hotvane_add_perf_test(linux_perf_perf_tests
    SOURCES linux_perf_convert_perf_test.cpp
    DEPS hotvane::capture_linux_perf hotvane::trace)
endif()

# WP-65w perf budget: the ETW live decode path (platform independent).
hotvane_add_perf_test(etw_live_perf_tests
  SOURCES etw_live_perf_test.cpp
  DEPS hotvane::capture hotvane::etlconvert)
