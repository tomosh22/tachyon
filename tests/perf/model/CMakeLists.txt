hotvane_add_perf_test(model_perf_tests SOURCES model_load_perf_test.cpp live_snapshot_perf_test.cpp live_encoder_perf_test.cpp
  DEPS hotvane::model hotvane::control hotvane::trace)
