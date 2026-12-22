// UTF-8 <-> std::filesystem::path helpers (Windows paths are UTF-16 natively; settings and argv are UTF-8).
#pragma once

#include <filesystem>
#include <functional>
#include <string>
#include <string_view>

namespace hotvane::viewer {

// Thread-safe: pure function.
std::filesystem::path pathFromUtf8(std::string_view utf8);
// Thread-safe: pure function.
std::string pathToUtf8(const std::filesystem::path& path);

using EnvLookup = std::function<std::string(const char* name)>;

// Thread-safe: reads the process environment. Returns an empty string if unset.
std::string getEnvironmentVariable(const char* name);

// Thread-safe: pure function. User config directory: %APPDATA%/Hotvane when `windowsStyle`, otherwise
// $XDG_CONFIG_HOME/hotvane falling back to ~/.config/hotvane. Empty path if no base directory is known.
std::filesystem::path configDirFromEnv(const EnvLookup& env, bool windowsStyle);

// Thread-safe: pure function. User cache directory for downloaded symbols: %LOCALAPPDATA%/Hotvane/symbols
// when `windowsStyle`, otherwise $XDG_CACHE_HOME/hotvane/symbols falling back to ~/.cache/hotvane/symbols.
// Empty path if no base directory is known.
std::filesystem::path symbolCacheDirFromEnv(const EnvLookup& env, bool windowsStyle);

// Thread-safe: reads the process environment. symbolCacheDirFromEnv for the real environment and platform.
std::filesystem::path defaultSymbolCacheDir();

// Thread-safe: reads the process environment. configDirFromEnv for the real environment and platform.
std::filesystem::path defaultConfigDir();

// Thread-safe: file system lookups only. Files of an installation (cmake/packaging.cmake), found relative to
// the directory of the running program: "<prefix>/bin/hotvane-viewer" ->
// "<prefix>/samples/frame-hitch.hotvane" and
// "<prefix>/docs/index.html". Empty when the file is not there (a build tree).
std::filesystem::path installedSampleTrace(const std::filesystem::path& programDir);
std::filesystem::path installedUserGuide(const std::filesystem::path& programDir);

}  // namespace hotvane::viewer
