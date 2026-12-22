#include "core/version.h"

#ifndef HOTVANE_VERSION_STRING
#error "HOTVANE_VERSION_STRING must be defined by the build"
#endif
#ifndef HOTVANE_GIT_REVISION
#define HOTVANE_GIT_REVISION "unknown"
#endif

namespace hotvane::core {

const char* versionString() {
  return HOTVANE_VERSION_STRING;
}

const char* gitRevision() {
  return HOTVANE_GIT_REVISION;
}

std::string versionLine(const char* program) {
  return std::string(program) + " " + versionString() + " (" + gitRevision() + ")";
}

}  // namespace hotvane::core
