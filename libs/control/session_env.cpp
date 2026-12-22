#include "control/session_env.h"

#include "core/platform.h"

#include <cstdlib>

namespace tachyon::control {

void addSessionEnvironment(StartRequest& request) {
#if TACHYON_PLATFORM_LINUX
  if (request.mode != capture::CaptureMode::Launch) return;
  for (const char* name :
       {"DISPLAY", "WAYLAND_DISPLAY", "XAUTHORITY", "XDG_RUNTIME_DIR", "XDG_SESSION_TYPE",
        "XDG_CURRENT_DESKTOP", "DBUS_SESSION_BUS_ADDRESS", "PATH", "LD_LIBRARY_PATH", "LANG", "LC_ALL"}) {
    if (const char* value = std::getenv(name); value != nullptr) request.env.try_emplace(name, value);
  }
#else
  (void)request;
#endif
}

}  // namespace tachyon::control
