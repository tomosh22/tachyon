// WP-41: the Session Explorer's data: CaptureInfo metadata from tracegen fixtures and written traces, missing
// and unreadable files as row states, the (path, mtime, size) cache, sort / filter, and deletion of a trace
// together with the sibling files the backends write.
#include "capture_test_util.h"
#include "viewer/capture/session_catalog.h"

#include <fstream>

using namespace hotvane;
using namespace hotvane::viewer;
using namespace hotvane::viewer::capture_test;

namespace {

void touch(const fs::path& p, const std::string& content = "x") {
  fs::create_directories(p.parent_path());
  std::ofstream(p, std::ios::binary | std::ios::trunc) << content;
}

std::vector<SessionInfo> refreshAndWait(SessionCatalog& catalog, std::vector<fs::path> recent,
                                        const fs::path& dir) {
  catalog.refresh(std::move(recent), dir);
  catalog.waitIdle();
  std::vector<SessionInfo> rows;
  catalog.poll(rows);
  return rows;
}

const SessionInfo* find(const std::vector<SessionInfo>& rows, const fs::path& path) {
  for (const SessionInfo& r : rows)
    if (r.path == path) return &r;
  return nullptr;
}

}  // namespace

TEST(SessionInfo, ReadsTracegenFixtureMetadata) {
  const SessionInfo info = readSessionInfo(fixture("tiny.hotvane"));
  ASSERT_EQ(info.state, SessionState::Ok) << info.error;
  EXPECT_TRUE(info.hasCaptureInfo);
  EXPECT_GT(info.samplingHz, 0u);
  EXPECT_EQ(info.agentVersion.rfind("tracegen-", 0), 0u) << info.agentVersion;
  EXPECT_GT(info.durationS, 0.0);
  EXPECT_EQ(info.sizeBytes, fs::file_size(fixture("tiny.hotvane")));
  EXPECT_GT(info.mtime, 0);
  EXPECT_FALSE(info.partial);
  EXPECT_EQ(info.eventsLost, 0u);
}

TEST(SessionInfo, ReadsConverterStyleCaptureInfo) {
  TempDir dir("sess_info");
  const fs::path file = dir.path() / "game.hotvane";
  status_test::writeTrace(file,
                          R"({"agent_version":"1.2.3","sampling_hz":8000,"events_lost":17,"mode":"process",
                              "target_pids":[4321],
                              "capture_options":{"mode":"launch","exe":"/games/game","pid":0}})");
  const SessionInfo info = readSessionInfo(file);
  ASSERT_EQ(info.state, SessionState::Ok) << info.error;
  EXPECT_EQ(info.mode, "launch") << "capture_options.mode wins over the converter's mode";
  EXPECT_EQ(info.exe, "/games/game");
  EXPECT_EQ(info.pid, 4321u) << "falls back to the single target pid";
  EXPECT_EQ(info.samplingHz, 8000u);
  EXPECT_EQ(info.eventsLost, 17u);
  EXPECT_EQ(info.agentVersion, "1.2.3");
  EXPECT_NEAR(info.durationS, 0.002, 1e-5);
}

TEST(SessionInfo, MissingCaptureInfoStillGivesAnOkRow) {
  TempDir dir("sess_noinfo");
  const fs::path file = dir.path() / "bare.hotvane";
  status_test::writeTrace(file, "");
  SessionInfo info = readSessionInfo(file);
  EXPECT_EQ(info.state, SessionState::Ok);
  EXPECT_FALSE(info.hasCaptureInfo);
  EXPECT_EQ(info.samplingHz, 0u);
  status_test::writeTrace(file, "this is not json");
  info = readSessionInfo(file);
  EXPECT_EQ(info.state, SessionState::Ok);
  EXPECT_FALSE(info.hasCaptureInfo);
}

TEST(SessionInfo, PartialTracesAreFlagged) {
  TempDir dir("sess_partial");
  const fs::path file = dir.path() / "crashed.hotvane";
  status_test::writeTrace(file, R"({"sampling_hz":1000})", /*finish=*/false);
  const SessionInfo info = readSessionInfo(file);
  ASSERT_EQ(info.state, SessionState::Ok) << info.error;
  EXPECT_TRUE(info.partial);
}

TEST(SessionInfo, MissingAndUnreadableFilesAreStatesNotErrors) {
  TempDir dir("sess_bad");
  EXPECT_EQ(readSessionInfo(dir.path() / "gone.hotvane").state, SessionState::Missing);
  touch(dir.path() / "garbage.hotvane", "this is not a trace file at all, just text");
  SessionInfo garbage = readSessionInfo(dir.path() / "garbage.hotvane");
  EXPECT_EQ(garbage.state, SessionState::Unreadable);
  EXPECT_FALSE(garbage.error.empty());
  EXPECT_GT(garbage.sizeBytes, 0u);
  touch(dir.path() / "empty.hotvane", "");
  EXPECT_EQ(readSessionInfo(dir.path() / "empty.hotvane").state, SessionState::Unreadable);
  fs::create_directories(dir.path() / "dir.hotvane");
  EXPECT_EQ(readSessionInfo(dir.path() / "dir.hotvane").state, SessionState::Unreadable);
  // A truncated copy of a real trace.
  const fs::path cut = dir.path() / "cut.hotvane";
  fs::copy_file(fixture("tiny.hotvane"), cut);
  fs::resize_file(cut, 40);
  EXPECT_EQ(readSessionInfo(cut).state, SessionState::Unreadable);
}

TEST(SessionCatalogTest, ListsRecentFilesAndTheCapturesDirectory) {
  TempDir dir("sess_list");
  const fs::path captures = dir.path() / "captures";
  const fs::path elsewhere = dir.path() / "elsewhere";
  fs::create_directories(captures);
  fs::create_directories(elsewhere);
  fs::copy_file(fixture("tiny.hotvane"), captures / "a.hotvane");
  fs::copy_file(fixture("tiny.hotvane"), captures / "b.HOTVANE");
  fs::copy_file(fixture("tiny.hotvane"), elsewhere / "recent.hotvane");
  touch(captures / "notes.txt");
  touch(captures / "a.hotvane.etl");  // a sibling is not a row
  touch(captures / "bad.hotvane", "junk");
  const fs::path stale = elsewhere / "deleted.hotvane";

  SessionCatalog catalog;
  const auto rows =
      refreshAndWait(catalog, {elsewhere / "recent.hotvane", stale, captures / "a.hotvane"}, captures);
  ASSERT_EQ(rows.size(), 5u) << "a, b, bad, recent, stale (a is listed once)";
  const SessionInfo* a = find(rows, captures / "a.hotvane");
  ASSERT_NE(a, nullptr);
  EXPECT_EQ(a->state, SessionState::Ok);
  EXPECT_TRUE(a->recent);
  EXPECT_TRUE(a->inCapturesDir);
  const SessionInfo* b = find(rows, captures / "b.HOTVANE");
  ASSERT_NE(b, nullptr);
  EXPECT_EQ(b->state, SessionState::Ok);
  EXPECT_FALSE(b->recent);
  const SessionInfo* recent = find(rows, elsewhere / "recent.hotvane");
  ASSERT_NE(recent, nullptr);
  EXPECT_TRUE(recent->recent);
  EXPECT_FALSE(recent->inCapturesDir);
  ASSERT_NE(find(rows, stale), nullptr);
  EXPECT_EQ(find(rows, stale)->state, SessionState::Missing);
  EXPECT_EQ(find(rows, captures / "bad.hotvane")->state, SessionState::Unreadable);
  EXPECT_EQ(find(rows, captures / "notes.txt"), nullptr);
}

TEST(SessionCatalogTest, CachesByPathMtimeAndSize) {
  TempDir dir("sess_cache");
  fs::copy_file(fixture("tiny.hotvane"), dir.path() / "one.hotvane");
  fs::copy_file(fixture("tiny.hotvane"), dir.path() / "two.hotvane");
  SessionCatalog catalog;
  auto rows = refreshAndWait(catalog, {}, dir.path());
  ASSERT_EQ(rows.size(), 2u);
  EXPECT_EQ(catalog.metadataReads(), 2u);

  rows = refreshAndWait(catalog, {}, dir.path());
  ASSERT_EQ(rows.size(), 2u);
  EXPECT_EQ(catalog.metadataReads(), 2u) << "unchanged files come from the cache";
  EXPECT_EQ(rows[0].state, SessionState::Ok);

  // A rewritten file (new size) is read again; the other stays cached.
  status_test::writeTrace(dir.path() / "two.hotvane", R"({"sampling_hz":77})");
  rows = refreshAndWait(catalog, {}, dir.path());
  EXPECT_EQ(catalog.metadataReads(), 3u);
  const SessionInfo* two = find(rows, dir.path() / "two.hotvane");
  ASSERT_NE(two, nullptr);
  EXPECT_EQ(two->samplingHz, 77u);

  // Same size, new mtime: read again.
  fs::last_write_time(dir.path() / "one.hotvane", fs::file_time_type::clock::now() - std::chrono::hours(5));
  refreshAndWait(catalog, {}, dir.path());
  EXPECT_EQ(catalog.metadataReads(), 4u);
}

TEST(SessionCatalogTest, AFileThatDisappearsBecomesMissingAndAnEmptyDirectoryIsFine) {
  TempDir dir("sess_vanish");
  fs::copy_file(fixture("tiny.hotvane"), dir.path() / "x.hotvane");
  SessionCatalog catalog;
  auto rows = refreshAndWait(catalog, {dir.path() / "x.hotvane"}, dir.path() / "no-such-dir");
  ASSERT_EQ(rows.size(), 1u);
  EXPECT_EQ(rows[0].state, SessionState::Ok);
  fs::remove(dir.path() / "x.hotvane");
  rows = refreshAndWait(catalog, {dir.path() / "x.hotvane"}, {});
  ASSERT_EQ(rows.size(), 1u);
  EXPECT_EQ(rows[0].state, SessionState::Missing);
  rows = refreshAndWait(catalog, {}, {});
  EXPECT_TRUE(rows.empty());
}

TEST(SessionCatalogTest, DestroyingWhileScanningIsClean) {
  TempDir dir("sess_destroy");
  for (int i = 0; i < 20; ++i)
    fs::copy_file(fixture("tiny.hotvane"), dir.path() / ("t" + std::to_string(i) + ".hotvane"));
  {
    SessionCatalog catalog;
    catalog.refresh({}, dir.path());
  }
  SUCCEED();
}

TEST(SessionSortFilter, SortsByTimeNameAndSize) {
  auto row = [](const char* name, int64_t mtime, uint64_t size, SessionState state = SessionState::Ok) {
    SessionInfo r;
    r.path = fs::path("/c") / name;
    r.mtime = mtime;
    r.sizeBytes = size;
    r.state = state;
    return r;
  };
  const std::vector<SessionInfo> rows = {row("b.hotvane", 200, 5), row("A.hotvane", 300, 50),
                                         row("gone.hotvane", 0, 0, SessionState::Missing),
                                         row("c.hotvane", 100, 500)};
  auto names = [](const std::vector<SessionInfo>& v) {
    std::vector<std::string> out;
    for (const SessionInfo& r : v) out.push_back(pathToUtf8(r.path.filename()));
    return out;
  };
  EXPECT_EQ(names(sortSessions(rows, SessionSort::Time, false)),
            (std::vector<std::string>{"A.hotvane", "b.hotvane", "c.hotvane", "gone.hotvane"}));
  EXPECT_EQ(names(sortSessions(rows, SessionSort::Time, true)),
            (std::vector<std::string>{"c.hotvane", "b.hotvane", "A.hotvane", "gone.hotvane"}));
  EXPECT_EQ(names(sortSessions(rows, SessionSort::Name, true)),
            (std::vector<std::string>{"A.hotvane", "b.hotvane", "c.hotvane", "gone.hotvane"}));
  EXPECT_EQ(names(sortSessions(rows, SessionSort::Name, false)),
            (std::vector<std::string>{"gone.hotvane", "c.hotvane", "b.hotvane", "A.hotvane"}));
  EXPECT_EQ(names(sortSessions(rows, SessionSort::Size, false)),
            (std::vector<std::string>{"c.hotvane", "A.hotvane", "b.hotvane", "gone.hotvane"}));
  EXPECT_EQ(names(sortSessions(rows, SessionSort::Size, true)),
            (std::vector<std::string>{"b.hotvane", "A.hotvane", "c.hotvane", "gone.hotvane"}));
}

TEST(SessionSortFilter, FiltersByNameTargetAndMode) {
  SessionInfo a;
  a.path = "/c/alpha.hotvane";
  a.exe = "/games/Doom";
  a.mode = "launch";
  SessionInfo b;
  b.path = "/c/beta.hotvane";
  b.mode = "system";
  b.agentVersion = "9.9";
  const std::vector<SessionInfo> rows = {a, b};
  EXPECT_EQ(filterSessions(rows, "").size(), 2u);
  EXPECT_EQ(filterSessions(rows, "ALPHA").size(), 1u);
  EXPECT_EQ(filterSessions(rows, "doom").size(), 1u);
  EXPECT_EQ(filterSessions(rows, "system")[0].path, b.path);
  EXPECT_EQ(filterSessions(rows, "9.9").size(), 1u);
  EXPECT_TRUE(filterSessions(rows, "zzz").empty());
}

TEST(SessionDelete, RemovesTheTraceAndExistingSiblingsOnly) {
  TempDir dir("sess_delete");
  const fs::path trace = dir.path() / "run.hotvane";
  fs::copy_file(fixture("tiny.hotvane"), trace);
  touch(dir.path() / "run.hotvane.etl");
  touch(dir.path() / "run.hotvane.perfspool" / "session.json");
  touch(dir.path() / "run.hotvane.perfspool" / "data-000000.bin");
  touch(dir.path() / "run.hotvane.inst" / "pid-1.spool");
  // Things that must survive: other traces and look-alikes.
  fs::copy_file(fixture("tiny.hotvane"), dir.path() / "other.hotvane");
  touch(dir.path() / "other.hotvane.etl");
  touch(dir.path() / "run.hotvane.bak");
  touch(dir.path() / "run.etl");
  touch(dir.path() / "run.hotvane.2.etl");
  touch(dir.path() / "sub" / "run.hotvane.etl");

  const std::vector<fs::path> planned = sessionFilesFor(trace);
  EXPECT_EQ(planned.size(), 4u);
  std::vector<fs::path> removed;
  ASSERT_TRUE(deleteSession(trace, &removed).ok());
  EXPECT_EQ(removed.size(), 4u);
  EXPECT_FALSE(fs::exists(trace));
  EXPECT_FALSE(fs::exists(dir.path() / "run.hotvane.etl"));
  EXPECT_FALSE(fs::exists(dir.path() / "run.hotvane.perfspool"));
  EXPECT_FALSE(fs::exists(dir.path() / "run.hotvane.inst"));
  EXPECT_TRUE(fs::exists(dir.path() / "other.hotvane"));
  EXPECT_TRUE(fs::exists(dir.path() / "other.hotvane.etl"));
  EXPECT_TRUE(fs::exists(dir.path() / "run.hotvane.bak"));
  EXPECT_TRUE(fs::exists(dir.path() / "run.etl"));
  EXPECT_TRUE(fs::exists(dir.path() / "run.hotvane.2.etl"));
  EXPECT_TRUE(fs::exists(dir.path() / "sub" / "run.hotvane.etl"));
}

TEST(SessionDelete, OnlyExistingSiblingsAreListedAndOnlyTraceFilesAreDeleted) {
  TempDir dir("sess_delete2");
  const fs::path trace = dir.path() / "lonely.hotvane";
  fs::copy_file(fixture("tiny.hotvane"), trace);
  EXPECT_EQ(sessionFilesFor(trace), (std::vector<fs::path>{trace}));
  // A stale entry whose trace is gone but whose spool remains still cleans the spool.
  touch(dir.path() / "orphan.hotvane.inst" / "x");
  EXPECT_EQ(sessionFilesFor(dir.path() / "orphan.hotvane").size(), 1u);

  touch(dir.path() / "precious.txt");
  const Result<void> refused = deleteSession(dir.path() / "precious.txt");
  EXPECT_FALSE(refused.ok());
  EXPECT_TRUE(fs::exists(dir.path() / "precious.txt"));
  EXPECT_TRUE(deleteSession(dir.path() / "never-existed.hotvane").ok())
      << "nothing to delete is not an error";
}

TEST(SessionDelete, ADirectoryNamedLikeATraceIsRefused) {
  TempDir dir("sess_delete_dir");
  const fs::path notATrace = dir.path() / "folder.hotvane";
  touch(notATrace / "keep.txt");
  EXPECT_FALSE(deleteSession(notATrace).ok());
  EXPECT_TRUE(fs::exists(notATrace / "keep.txt"));
}

#if !defined(_WIN32)
TEST(SessionDelete, ASymlinkedSpoolIsUnlinkedNotFollowed) {
  TempDir dir("sess_delete_link");
  const fs::path trace = dir.path() / "link.hotvane";
  fs::copy_file(fixture("tiny.hotvane"), trace);
  touch(dir.path() / "precious" / "keep.txt");
  fs::create_directory_symlink(dir.path() / "precious", dir.path() / "link.hotvane.inst");
  ASSERT_TRUE(deleteSession(trace).ok());
  EXPECT_FALSE(fs::exists(fs::symlink_status(dir.path() / "link.hotvane.inst")));
  EXPECT_TRUE(fs::exists(dir.path() / "precious" / "keep.txt")) << "the link target must survive";
}
#endif

TEST(SessionReveal, BuildsThePlatformCommand) {
  const LaunchSpec spec = revealSpec(fs::path("/data") / "captures" / "a.hotvane");
#if defined(_WIN32)
  EXPECT_EQ(spec.exe, fs::path("explorer.exe"));
  ASSERT_EQ(spec.args.size(), 1u);
  EXPECT_EQ(spec.args[0].rfind("/select,", 0), 0u);
#else
  EXPECT_EQ(spec.exe, fs::path("xdg-open"));
  ASSERT_EQ(spec.args.size(), 1u);
  EXPECT_EQ(spec.args[0], pathToUtf8(fs::path("/data") / "captures"));
#endif
  EXPECT_FALSE(spec.elevate);
}

TEST(SessionFormat, FileSizesAndTimes) {
  EXPECT_EQ(formatFileSize(0), "0 B");
  EXPECT_EQ(formatFileSize(1023), "1023 B");
  EXPECT_EQ(formatFileSize(1536), "1.5 KiB");
  EXPECT_EQ(formatFileSize(5ull * 1024 * 1024), "5.0 MiB");
  EXPECT_EQ(formatFileSize(3ull * 1024 * 1024 * 1024), "3.00 GiB");
  EXPECT_EQ(formatSessionTime(0), "");
  EXPECT_EQ(formatSessionTime(1'700'000'000).size(), 19u);
}
