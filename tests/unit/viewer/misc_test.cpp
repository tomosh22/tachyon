// Small pure pieces of the viewer: CLI parsing, command matching, directory listing, scale maths.
#include "viewer/cli_args.h"
#include "viewer/command_registry.h"
#include "viewer/file_browser.h"
#include "viewer/paths.h"
#include "viewer/settings.h"
#include "viewer/theme.h"

#include <gtest/gtest.h>

#include <map>

#include <fstream>

using namespace hotvane::viewer;
namespace fs = std::filesystem;

TEST(CliArgs, ParsesPositionalConfigAndSelftest) {
  const CliArgs a = parseCliArgs({"--config", "c.json", "trace.hotvane"});
  EXPECT_TRUE(a.error.empty());
  EXPECT_EQ(a.openPath, fs::path("trace.hotvane"));
  EXPECT_EQ(a.configPath, fs::path("c.json"));
  EXPECT_FALSE(a.selftestPath);

  const CliArgs b = parseCliArgs({"--selftest", "t.hotvane"});
  EXPECT_EQ(b.selftestPath, fs::path("t.hotvane"));
  EXPECT_TRUE(parseCliArgs({"-h"}).help);
}

TEST(CliArgs, DemoSelectIsAFlagForScreenshots) {  // WP-67e
  EXPECT_FALSE(parseCliArgs({"t.hotvane"}).demoSelect);
  const CliArgs a = parseCliArgs({"--demo-select", "t.hotvane"});
  EXPECT_TRUE(a.error.empty());
  EXPECT_TRUE(a.demoSelect);
  EXPECT_EQ(a.openPath, fs::path("t.hotvane"));
}

TEST(CliArgs, RejectsBadInput) {
  EXPECT_FALSE(parseCliArgs({"--selftest"}).error.empty());
  EXPECT_FALSE(parseCliArgs({"--bogus"}).error.empty());
  EXPECT_FALSE(parseCliArgs({"a", "b"}).error.empty());
}

TEST(CommandRegistry, MatchesAndRuns) {
  CommandRegistry r;
  int ran = 0;
  r.add({"a", "File: Open Trace", "", [&] { ++ran; }});
  r.add({"b", "View: Toggle Theme", "", nullptr});
  r.add({"c", "Help: Open Palette", "", nullptr});

  EXPECT_EQ(r.match("").size(), 3u);
  const auto open = r.match("open");
  ASSERT_EQ(open.size(), 2u);
  const auto prefix = r.match("view");
  ASSERT_EQ(prefix.size(), 1u);
  EXPECT_EQ(prefix[0]->id, "b");
  const auto fuzzy = r.match("ttheme");  // subsequence
  ASSERT_EQ(fuzzy.size(), 1u);
  EXPECT_EQ(fuzzy[0]->id, "b");
  EXPECT_TRUE(r.match("zzz").empty());

  EXPECT_TRUE(r.run("a"));
  EXPECT_EQ(ran, 1);
  EXPECT_FALSE(r.run("missing"));

  r.add({"a", "File: Open Trace v2", "", nullptr});  // same id replaces
  EXPECT_EQ(r.commands().size(), 3u);
}

TEST(FileBrowser, ListsDirectoriesFirstAndFiltersByExtension) {
  const fs::path dir = fs::path(HOTVANE_BINARY_DIR) / "viewer_listing_test";
  fs::remove_all(dir);
  fs::create_directories(dir / "zdir");
  fs::create_directories(dir / "Adir");
  std::ofstream(dir / "b.hotvane") << "x";
  std::ofstream(dir / "A.HOTVANE") << "xy";
  std::ofstream(dir / "c.txt") << "x";

  const DirListing filtered = listDirectory(dir, ".hotvane");
  ASSERT_TRUE(filtered.error.empty());
  ASSERT_EQ(filtered.entries.size(), 4u);
  EXPECT_EQ(filtered.entries[0].name, "Adir");
  EXPECT_EQ(filtered.entries[1].name, "zdir");
  EXPECT_EQ(filtered.entries[2].name, "A.HOTVANE");
  EXPECT_EQ(filtered.entries[2].size, 2u);
  EXPECT_EQ(filtered.entries[3].name, "b.hotvane");

  EXPECT_EQ(listDirectory(dir, "").entries.size(), 5u);
  EXPECT_FALSE(listDirectory(dir / "nope", "").error.empty());
  fs::remove_all(dir);
}

TEST(Theme, EffectiveScaleIsClamped) {
  EXPECT_FLOAT_EQ(effectiveUiScale(1.0f, 1.0f), 1.0f);
  EXPECT_FLOAT_EQ(effectiveUiScale(2.0f, 1.5f), 3.0f);
  EXPECT_FLOAT_EQ(effectiveUiScale(4.0f, 4.0f), Settings::kMaxUiScale);
  EXPECT_FLOAT_EQ(effectiveUiScale(0.1f, 0.1f), Settings::kMinUiScale);
}

TEST(ViewerPaths, SymbolCacheDirFollowsPlatformConventions) {
  const auto env = [](std::map<std::string, std::string> vars) {
    return [vars](const char* name) {
      const auto it = vars.find(name);
      return it == vars.end() ? std::string() : it->second;
    };
  };
  EXPECT_EQ(symbolCacheDirFromEnv(env({{"XDG_CACHE_HOME", "/x"}, {"HOME", "/h"}}), false),
            std::filesystem::path("/x/hotvane/symbols"));
  EXPECT_EQ(symbolCacheDirFromEnv(env({{"HOME", "/h"}}), false),
            std::filesystem::path("/h/.cache/hotvane/symbols"));
  EXPECT_EQ(symbolCacheDirFromEnv(env({{"LOCALAPPDATA", "C:/L"}}), true),
            std::filesystem::path("C:/L/Hotvane/symbols"));
  EXPECT_TRUE(symbolCacheDirFromEnv(env({}), false).empty());
  EXPECT_TRUE(symbolCacheDirFromEnv(env({}), true).empty());
  // No symbol servers unless configured.
  EXPECT_TRUE(Settings{}.symbolServers.empty());
}

TEST(InstalledFiles, AreFoundBesideTheProgramDirectoryOnlyWhenTheyExist) {
  const fs::path prefix = fs::path(::testing::TempDir()) / "hotvane_installed_files";
  fs::remove_all(prefix);
  fs::create_directories(prefix / "bin");
  EXPECT_TRUE(installedSampleTrace(prefix / "bin").empty());
  EXPECT_TRUE(installedUserGuide({}).empty());
  fs::create_directories(prefix / "samples");
  fs::create_directories(prefix / "docs");
  std::ofstream(prefix / "samples" / "frame-hitch.hotvane") << "x";
  std::ofstream(prefix / "docs" / "index.html") << "x";
  EXPECT_EQ(installedSampleTrace(prefix / "bin"), prefix / "samples" / "frame-hitch.hotvane");
  EXPECT_EQ(installedUserGuide(prefix / "bin"), prefix / "docs" / "index.html");
  fs::remove_all(prefix);
}

TEST(CliArgs, VersionIsAFlag) {
  EXPECT_FALSE(parseCliArgs({"t.hotvane"}).version);
  EXPECT_TRUE(parseCliArgs({"--version"}).version);
}
