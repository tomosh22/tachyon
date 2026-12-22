// tachyon-viewer entry point. SDL_main.h renames main() so SDL2main can provide the Windows entry point
// (UTF-8 argv).
#include "core/version.h"
#include "viewer/app.h"
#include "viewer/bench.h"
#include "viewer/cli_args.h"
#include "viewer/os_theme.h"
#include "viewer/paths.h"

#include <SDL.h>
#include <SDL_main.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <unistd.h>
#endif

#include <cstdio>
#include <iostream>
#include <string>
#include <vector>

namespace {

// Windows: this is a GUI program, so a shell gives it no standard streams unless they are redirected. Borrow
// the console of the shell, if there is one, so that --help and --selftest print there.
void attachToParentConsole() {
#ifdef _WIN32
  const HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
  if (out != nullptr && out != INVALID_HANDLE_VALUE) return;  // redirected to a file or pipe
  if (!AttachConsole(ATTACH_PARENT_PROCESS)) return;          // started from the desktop
  FILE* ignored = nullptr;
  (void)freopen_s(&ignored, "CONOUT$", "w", stdout);
  (void)freopen_s(&ignored, "CONOUT$", "w", stderr);
  std::cout.clear();
  std::cerr.clear();
#endif
}

// The window could not be created. Whoever started the viewer from the desktop does not see stderr.
void reportStartupFailure(const std::string& error) {
  std::cerr << "tachyon-viewer: " << error << '\n';
#ifndef _WIN32
  if (isatty(STDERR_FILENO)) return;
#endif
  const std::string text =
      error +
      "\n\nTachyon needs a graphics driver with OpenGL 3.3. Updating the graphics driver "
      "usually helps; over Remote Desktop, start the viewer on the machine itself.";
  SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Tachyon cannot start", text.c_str(), nullptr);
}

}  // namespace

int main(int argc, char** argv) {
  using namespace tachyon::viewer;
  attachToParentConsole();
  std::vector<std::string> args;
  for (int i = 1; i < argc; ++i) args.emplace_back(argv[i]);
  const CliArgs cli = parseCliArgs(args);
  if (!cli.error.empty()) {
    std::cerr << "tachyon-viewer: " << cli.error << '\n' << cliUsage();
    return 2;
  }
  if (cli.help) {
    std::cout << cliUsage();
    return 0;
  }
  if (cli.version) {
    std::cout << tachyon::core::versionLine("tachyon-viewer") << '\n';
    return 0;
  }

  AppOptions options;
  if (cli.configPath) options.configPath = *cli.configPath;

  if (cli.selftestPath) {
    // Headless: no SDL video, no GL; layout and settings are neither read for writing nor persisted.
    options = makeHeadlessOptions(options);
    App app(makeNullRenderer(), options);
    std::string error;
    if (!app.init(error)) {
      std::cerr << "selftest: FAILED init: " << error << '\n';
      return 1;
    }
    const int rc = app.runSelfTest(*cli.selftestPath, 100, std::cout);
    std::cout.flush();
    return rc;
  }

  if (cli.benchPath) {
    // Headless frame-time benchmark (WP-64): a tall display so that all rows of a big trace are on screen.
    options = makeHeadlessOptions(options);
    options.streamingLoad = false;
    App app(makeNullRenderer(1920.0f, 6000.0f), options);
    std::string error;
    if (!app.init(error)) {
      std::cerr << "bench: FAILED init: " << error << '\n';
      return 1;
    }
    BenchOptions bench;
    bench.framesPerPhase = cli.benchFrames;
    const int rc = runBench(app, *cli.benchPath, bench, std::cout);
    std::cout.flush();
    return rc;
  }

  // WP-67e: the interactive viewer follows the OS light / dark preference (ThemeKind::System).
  options.osThemeProbe = &queryOsColorScheme;
  options.demoSelect = cli.demoSelect;
  App app(makeSdlGlRenderer(), options);
  std::string error;
  if (!app.init(error)) {
    reportStartupFailure(error);
    return 1;
  }
  if (cli.openPath) app.openFile(*cli.openPath);
  return app.run();
}
