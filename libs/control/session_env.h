// Variables of the desktop session for a program that an agent launches on behalf of this process.
//
// An agent started through pkexec or sudo has a reset environment: without this, a launched program would
// find no display, no session bus and not the user's $PATH.
#pragma once

#include "control/protocol.h"

namespace hotvane::control {

// Not thread-safe with respect to setenv(). Linux, launch requests: copies DISPLAY, WAYLAND_DISPLAY,
// XAUTHORITY, XDG_RUNTIME_DIR, XDG_SESSION_TYPE, XDG_CURRENT_DESKTOP, DBUS_SESSION_BUS_ADDRESS, PATH,
// LD_LIBRARY_PATH, LANG and LC_ALL from this process where they are set and the request does not set them
// itself. Only for an agent on this machine. No-op elsewhere: a Windows agent is elevated within the user's
// own session.
void addSessionEnvironment(StartRequest& request);

}  // namespace hotvane::control
