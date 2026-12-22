#include "viewer/capture/capture_paths.h"

#include "core/platform.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <fstream>

#if TACHYON_PLATFORM_WINDOWS
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/xattr.h>
#include <unistd.h>
#endif

namespace tachyon::viewer {

std::filesystem::path dataDirFromEnv(const EnvLookup& env, bool windowsStyle) {
  if (windowsStyle) {
    const std::string base = env("LOCALAPPDATA");
    return base.empty() ? std::filesystem::path() : pathFromUtf8(base) / "Tachyon";
  }
  const std::string xdg = env("XDG_DATA_HOME");
  if (!xdg.empty()) return pathFromUtf8(xdg) / "tachyon";
  const std::string home = env("HOME");
  return home.empty() ? std::filesystem::path() : pathFromUtf8(home) / ".local" / "share" / "tachyon";
}

std::filesystem::path defaultDataDir() {
  return dataDirFromEnv([](const char* name) { return getEnvironmentVariable(name); },
                        TACHYON_PLATFORM_WINDOWS != 0);
}

std::filesystem::path capturesDir(const CaptureSettings& settings) {
  if (!settings.capturesDir.empty()) return pathFromUtf8(settings.capturesDir);
  const std::filesystem::path data = defaultDataDir();
  return data.empty() ? std::filesystem::path("captures") : data / "captures";
}

std::filesystem::path defaultCaptureFile(const std::filesystem::path& dir, std::string_view stem,
                                         std::time_t when) {
  std::string clean;
  for (const char c : stem) {
    const unsigned char u = static_cast<unsigned char>(c);
    clean.push_back((std::isalnum(u) || c == '-' || c == '_' || c == '.' || u >= 0x80) ? c : '_');
  }
  while (!clean.empty() && clean.front() == '.') clean.erase(clean.begin());
  if (clean.empty()) clean = "capture";
  std::tm tm{};
#if TACHYON_PLATFORM_WINDOWS
  localtime_s(&tm, &when);
#else
  localtime_r(&when, &tm);
#endif
  char stamp[32];
  std::strftime(stamp, sizeof(stamp), "%Y%m%d-%H%M%S", &tm);
  return dir / pathFromUtf8(clean + "-" + stamp + ".tachyon");
}

namespace {

std::vector<std::string> splitArgumentsWindows(std::string_view text, std::string& error) {
  std::vector<std::string> out;
  std::string current;
  bool inToken = false;
  bool quoted = false;
  size_t i = 0;
  while (i < text.size()) {
    const char c = text[i];
    if (c == '\\') {
      size_t n = 0;
      while (i < text.size() && text[i] == '\\') {
        ++n;
        ++i;
      }
      inToken = true;
      if (i < text.size() && text[i] == '"') {
        current.append(n / 2, '\\');
        if (n % 2 == 1) {
          current.push_back('"');
          ++i;
        }  // else: the quote below toggles
      } else {
        current.append(n, '\\');
      }
      continue;
    }
    if (c == '"') {
      inToken = true;
      if (quoted && i + 1 < text.size() && text[i + 1] == '"') {
        current.push_back('"');  // "" inside quotes: a literal quote, still quoted
        i += 2;
        continue;
      }
      quoted = !quoted;
      ++i;
      continue;
    }
    if (!quoted && (c == ' ' || c == '\t' || c == '\n' || c == '\r')) {
      if (inToken) out.push_back(std::move(current));
      current.clear();
      inToken = false;
      ++i;
      continue;
    }
    current.push_back(c);
    inToken = true;
    ++i;
  }
  if (quoted) {
    error = "unterminated double quote";
    return {};
  }
  if (inToken) out.push_back(std::move(current));
  return out;
}

}  // namespace

std::vector<std::string> splitArguments(std::string_view text, std::string& error, ArgumentStyle style) {
  error.clear();
  if (style == ArgumentStyle::Native)
    style = TACHYON_PLATFORM_WINDOWS ? ArgumentStyle::Windows : ArgumentStyle::Posix;
  if (style == ArgumentStyle::Windows) return splitArgumentsWindows(text, error);
  std::vector<std::string> out;
  std::string current;
  bool inToken = false;
  char quote = 0;
  for (size_t i = 0; i < text.size(); ++i) {
    const char c = text[i];
    if (quote != 0) {
      if (c == quote) {
        quote = 0;
      } else if (quote == '"' && c == '\\' && i + 1 < text.size() &&
                 (text[i + 1] == '"' || text[i + 1] == '\\')) {
        current.push_back(text[++i]);
      } else {
        current.push_back(c);
      }
      continue;
    }
    if (c == '"' || c == '\'') {
      quote = c;
      inToken = true;
    } else if (c == '\\' && i + 1 < text.size() &&
               (text[i + 1] == ' ' || text[i + 1] == '"' || text[i + 1] == '\'' || text[i + 1] == '\\')) {
      current.push_back(text[++i]);
      inToken = true;
    } else if (std::isspace(static_cast<unsigned char>(c))) {
      if (inToken) out.push_back(std::move(current));
      current.clear();
      inToken = false;
    } else {
      current.push_back(c);
      inToken = true;
    }
  }
  if (quote != 0) {
    error = std::string("unterminated ") + (quote == '"' ? "double" : "single") + " quote";
    return {};
  }
  if (inToken) out.push_back(std::move(current));
  return out;
}

std::filesystem::path currentExecutablePath() {
#if TACHYON_PLATFORM_WINDOWS
  std::wstring buffer(32768, L'\0');
  const DWORD n = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
  if (n == 0 || n >= buffer.size()) return {};
  buffer.resize(n);
  return std::filesystem::path(buffer);
#else
  std::error_code ec;
  std::filesystem::path p = std::filesystem::read_symlink("/proc/self/exe", ec);
  return ec ? std::filesystem::path() : p;
#endif
}

bool currentProcessHasCapturePrivileges() {
#if TACHYON_PLATFORM_WINDOWS
  HANDLE token = nullptr;
  if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return false;
  TOKEN_ELEVATION elevation{};
  DWORD size = 0;
  const BOOL got = GetTokenInformation(token, TokenElevation, &elevation, sizeof(elevation), &size);
  CloseHandle(token);
  return got != 0 && elevation.TokenIsElevated != 0;
#else
  if (geteuid() == 0) return true;
  constexpr int kCapPerfmon = 38;
  std::ifstream status("/proc/self/status");
  std::string line;
  while (std::getline(status, line)) {
    if (line.rfind("CapEff:", 0) == 0) {
      const uint64_t caps = std::strtoull(line.c_str() + 7, nullptr, 16);
      return ((caps >> kCapPerfmon) & 1U) != 0;
    }
  }
  return false;
#endif
}

bool fileCapabilitiesAllowCapture(const unsigned char* data, size_t size) {
  // struct vfs_cap_data (linux/capability.h), little endian: u32 magic_etc, then {u32 permitted, inheritable}
  // twice. Bit 0 of magic_etc is the effective flag; revisions 2 and 3 have two words.
  const auto u32 = [&](size_t at) {
    return static_cast<uint32_t>(data[at]) | static_cast<uint32_t>(data[at + 1]) << 8 |
           static_cast<uint32_t>(data[at + 2]) << 16 | static_cast<uint32_t>(data[at + 3]) << 24;
  };
  if (data == nullptr || size < 20 || (u32(0) & 1u) == 0) return false;
  const uint64_t permitted = u32(4) | static_cast<uint64_t>(u32(12)) << 32;
  constexpr int kCapSysAdmin = 21, kCapPerfmon = 38;
  return ((permitted >> kCapPerfmon) & 1u) != 0 || ((permitted >> kCapSysAdmin) & 1u) != 0;
}

bool programHasCaptureCapabilities(const std::filesystem::path& program) {
#if TACHYON_PLATFORM_LINUX
  if (::access(program.c_str(), X_OK) != 0) return false;
  unsigned char data[64];
  const ssize_t n = ::getxattr(program.c_str(), "security.capability", data, sizeof data);
  return n > 0 && fileCapabilitiesAllowCapture(data, static_cast<size_t>(n));
#else
  (void)program;
  return false;
#endif
}

}  // namespace tachyon::viewer
