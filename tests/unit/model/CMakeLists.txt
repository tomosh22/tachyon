hotvane_add_test(model_tests
  SOURCES model_load_test.cpp model_robustness_test.cpp model_determinism_test.cpp streaming_load_test.cpp
  DEPS hotvane::model hotvane::trace nlohmann_json::nlohmann_json)
