hotvane_add_library(core
  SOURCES arena.cpp hash.cpp log.cpp time.cpp version.cpp
  PUBLIC_DEPS fmt::fmt
  PRIVATE_DEPS hotvane::xxhash)
set_source_files_properties(version.cpp PROPERTIES COMPILE_DEFINITIONS
  "HOTVANE_VERSION_STRING=\"${PROJECT_VERSION}\";HOTVANE_GIT_REVISION=\"${HOTVANE_GIT_REVISION}\"")
