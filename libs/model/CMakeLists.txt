hotvane_add_library(model
  SOURCES live_model.cpp model.cpp model_loader.cpp
  PUBLIC_DEPS hotvane::core hotvane::trace
  PRIVATE_DEPS nlohmann_json::nlohmann_json hotvane::zstd)
