// Paths of a start request, resolved the way a shell user expects.
//
// The agent is a separate process (often started elsewhere, or elevated by the viewer) and resolves relative
// names in its own working directory. For an agent on this machine the CLI therefore resolves them first, in
// the directory the command was typed in. Requests to a tcp:// agent are left alone: its files are not ours.
#pragma once

#include "control/protocol.h"

#include <filesystem>

namespace tachyon::cli {

// Not thread-safe with respect to changes of the working directory (reads it).
//   out_path: relative -> absolute; empty -> "<cwd>/capture-<unix time>.tachyon".
//   cwd:      launch only: relative -> absolute; empty -> `here`.
//   exe:      launch only: a relative path that names an existing file under `here` -> absolute. On POSIX a
//   bare
//             name is looked up in $PATH by the agent and stays as it is; on Windows the current directory
//             comes first, so a bare name that exists there is resolved too.
void resolveLocalPaths(control::StartRequest& request, const std::filesystem::path& here);

}  // namespace tachyon::cli
