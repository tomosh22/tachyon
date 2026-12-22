#include "cli/local_paths.h"

#include "core/platform.h"

#include <chrono>
#include <string>
#include <system_error>

namespace tachyon::cli {

namespace fs = std::filesystem;

void resolveLocalPaths(control::StartRequest& request, const fs::path& here) {
  if (here.empty()) return;  // the working directory is gone: leave everything to the agent
  const auto absolute = [&](const std::string& p) {
    return (here / fs::path(p)).lexically_normal().string();
  };
  if (request.out_path.empty()) {
    const auto now =
        std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch())
            .count();
    request.out_path = absolute("capture-" + std::to_string(now) + ".tachyon");
  } else if (fs::path(request.out_path).is_relative()) {
    request.out_path = absolute(request.out_path);
  }
  if (request.mode != capture::CaptureMode::Launch) return;

  const fs::path exe(request.exe);
  if (!request.exe.empty() && exe.is_relative()) {
    const bool bareName = !exe.has_parent_path();
    std::error_code ec;
    if ((!bareName || TACHYON_PLATFORM_WINDOWS) && fs::is_regular_file(here / exe, ec))
      request.exe = absolute(request.exe);
  }
  if (request.cwd.empty()) {
    request.cwd = here.string();
  } else if (fs::path(request.cwd).is_relative()) {
    request.cwd = absolute(request.cwd);
  }
}

}  // namespace tachyon::cli
