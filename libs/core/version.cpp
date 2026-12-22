#include "core/version.h"

#ifndef TACHYON_VERSION_STRING
#error "TACHYON_VERSION_STRING must be defined by the build"
#endif
#ifndef TACHYON_GIT_REVISION
#define TACHYON_GIT_REVISION "unknown"
#endif

namespace tachyon::core {

const char* versionString() {
  return TACHYON_VERSION_STRING;
}

const char* gitRevision() {
  return TACHYON_GIT_REVISION;
}

std::string versionLine(const char* program) {
  return std::string(program) + " " + versionString() + " (" + gitRevision() + ")";
}

}  // namespace tachyon::core
