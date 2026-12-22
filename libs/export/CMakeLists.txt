# WP-63: speedscope and Chrome trace event exporters. The library directory is `export` (the plan's name); the
# C++ namespace is hotvane::exporters because `export` is a C++20 keyword.
hotvane_add_library(export
  SOURCES chrome_trace.cpp json_writer.cpp speedscope.cpp
  PUBLIC_DEPS hotvane::core hotvane::trace hotvane::model hotvane::analysis hotvane::symbols)
