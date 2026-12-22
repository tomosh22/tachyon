// Product version. The number comes from project(VERSION) in the top-level CMakeLists.txt, the revision from
// git at configure time.
#pragma once

#include <string>

namespace tachyon::core {

// Thread-safe: constants. versionString() is "MAJOR.MINOR.PATCH"; gitRevision() is the short commit id, with
// "-dirty" appended for a modified tree, or "unknown" for a build outside a git checkout.
const char* versionString();
const char* gitRevision();

// Thread-safe. The line every program prints for --version: "<program> 0.9.0 (abc1234)".
std::string versionLine(const char* program);

}  // namespace tachyon::core
