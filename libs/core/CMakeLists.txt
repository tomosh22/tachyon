tachyon_add_library(core
  SOURCES arena.cpp hash.cpp log.cpp time.cpp version.cpp
  PUBLIC_DEPS fmt::fmt
  PRIVATE_DEPS tachyon::xxhash)
set_source_files_properties(version.cpp PROPERTIES COMPILE_DEFINITIONS
  "TACHYON_VERSION_STRING=\"${PROJECT_VERSION}\";TACHYON_GIT_REVISION=\"${TACHYON_GIT_REVISION}\"")
