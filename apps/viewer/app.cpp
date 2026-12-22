#include "viewer/app.h"

#include "viewer/dock_layout.h"

#include "analysis/query_executor.h"
#include "analysis/thread_states.h"
#include "core/log.h"
#include "core/platform.h"
#include "symbols/dia/dia_provider.h"
#include "symbols/dwarf/dwarf_provider.h"
#include "viewer/builtin_panels.h"
#include "viewer/callgraph/callgraph_panel.h"
#include "viewer/capture/capture_controller.h"
#include "viewer/capture/capture_paths.h"
#include "viewer/capture/session_explorer_panel.h"
#include "viewer/paths.h"
#include "viewer/source/source_panel.h"
#include "viewer/stats/function_stats_panel.h"
#include "viewer/status/symbol_paths.h"
#include "viewer/status/symbols_panel.h"
#include "viewer/theme.h"
#include "viewer/timeline/timeline_panel.h"

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <ostream>
#include <thread>
#include <unordered_map>

namespace hotvane::viewer {

namespace {

using Clock = std::chrono::steady_clock;

void drawSpinner(float radius, float thickness, ImU32 color) {
  const ImVec2 pos = ImGui::GetCursorScreenPos();
  const ImVec2 centre(pos.x + radius, pos.y + radius + 1.0f);
  ImDrawList* draw = ImGui::GetWindowDrawList();
  const float start = static_cast<float>(ImGui::GetTime()) * 6.0f;
  draw->PathClear();
  constexpr int kSegments = 24;
  for (int i = 0; i < kSegments; ++i) {
    const float a = start + (static_cast<float>(i) / kSegments) * 4.5f;
    draw->PathLineTo(ImVec2(centre.x + std::cos(a) * radius, centre.y + std::sin(a) * radius));
  }
  draw->PathStroke(color, 0, thickness);
  ImGui::Dummy(ImVec2(radius * 2.0f, radius * 2.0f + 2.0f));
}

}  // namespace

App::App(std::unique_ptr<IRenderer> renderer, AppOptions options)
    : m_renderer(std::move(renderer)),
      m_options(std::move(options)),
      m_queryExecutor(std::make_unique<analysis::QueryExecutor>(analysis::QueryExecutor::Options{2, 16})),
      m_toasts(m_options.toastClock) {}

App::~App() {
  m_osTheme.reset();  // joins the probe thread (it wakes the renderer) before the renderer is shut down
  m_jobs.cancelAll();
  m_capture.reset();  // joins the agent worker (it wakes the renderer) before the renderer is shut down
  m_live.reset();     // joins the live snapshot worker and the symbol workers of the live services
  m_symbolSetup.reset();
  m_document.reset();  // joins the symbol workers (they wake the renderer) before the renderer is shut down
  if (m_selectionSub != SelectionBus::kNoSubscription) m_selection.unsubscribe(m_selectionSub);
  if (m_imgui) {
    // Persist layout/settings while the context is still alive.
    if (m_options.persist) saveSettings();
  }
  m_panels.entries().clear();  // panels may hold ImGui state; destroy them before the context
  if (m_rendererUp) m_renderer->shutdown();
  if (m_imgui) ImGui::DestroyContext(m_imgui);
}

bool App::init(std::string& error) {
  if (m_options.configPath.empty()) {
    const std::filesystem::path dir = defaultConfigDir();
    if (!dir.empty()) m_settingsPath = dir / "settings.json";
  } else {
    m_settingsPath = m_options.configPath;
  }
  if (!m_settingsPath.empty()) m_settings = Settings::load(m_settingsPath);

  IMGUI_CHECKVERSION();
  m_imgui = ImGui::CreateContext();
  ImGuiIO& io = ImGui::GetIO();
  io.ConfigFlags |= ImGuiConfigFlags_DockingEnable | ImGuiConfigFlags_NavEnableKeyboard;
  io.IniFilename = nullptr;
  if (m_options.persist && !m_settingsPath.empty()) {
    std::error_code ec;
    std::filesystem::create_directories(m_settingsPath.parent_path(), ec);
    m_iniPath = pathToUtf8(m_settingsPath.parent_path() / "imgui.ini");
    io.IniFilename = m_iniPath.c_str();  // layout persists next to settings.json
  }

  if (!m_renderer->init(error)) {
    return false;
  }
  m_rendererUp = true;
  if (m_options.osThemeProbe) {
    // Never on the UI thread: the probe may run child processes. Until it answers, System means dark.
    m_osTheme = std::make_unique<OsThemeWatcher>(m_options.osThemeProbe, m_options.osThemePollMs,
                                                 ColorScheme::Dark, [this] { m_renderer->wake(); });
  }

  m_panels.add(makeTraceInfoPanel());
  m_panels.add(makeThreadsTimelinePanel());
  m_panels.add(makeThreadInteractionPanel());
  m_panels.add(makeCallGraphPanel());
  m_panels.add(makeFunctionListPanel());
  m_panels.add(makeButterflyPanel());
  m_panels.add(makeFunctionStatsPanel());  // the top strip of the default layout (Ctrl+F focuses its search)
  {
    SymbolsPanelHost host;
    host.addSymbolPath = [this] { m_commands.run("symbols.addPath"); };
    host.addServer = [this](const std::string& server, std::string& error) {
      return addSymbolServer(server, error);
    };
    host.removePath = [this](const std::string& path) { removeSymbolPath(path); };
    host.removeServer = [this](const std::string& server) { removeSymbolServer(server); };
    host.retry = [this] { rerunSymbolResolution(); };
    host.toast = [this](ToastLevel level, std::string text) { toast(level, std::move(text)); };
    host.pathProblems = [this]() -> const std::vector<std::string>& { return m_symbolPathProblems; };
    host.scanRunning = [this] { return symbolPathScanRunning(); };
    m_panels.add(makeSymbolsPanel(std::move(host)), false);  // opened from the status bar or the View menu
  }
  {
    // WP-45: the Source panel; its host persists the path mappings that "Locate file..." derives.
    SourcePanel::Host host;
    host.addRemap = [this](const symbols::SourceRemapRule& rule) {
      m_settings.addSourcePathMapping({rule.from, rule.to});
      if (m_options.persist) saveSettings();
      requestRedraw();
    };
    host.addRoot = [this](const std::filesystem::path& root) {
      m_settings.addSourceRoot(pathToUtf8(root));
      if (m_options.persist) saveSettings();
      requestRedraw();
    };
    host.toast = [this](ToastLevel level, std::string text) { toast(level, std::move(text)); };
    m_panels.add(makeSourcePanel(std::move(host)));  // bottom right of the default layout
  }
  {
    // WP-41: the agent connection / capture dialogs, the Capture panel and the Session Explorer.
    IRenderer* renderer = m_renderer.get();
    CaptureHost host;
    host.settings = &m_settings;
    host.jobs = &m_jobs;
    host.toast = [this](ToastLevel level, std::string text) { toast(level, std::move(text)); };
    host.openFile = [this](const std::filesystem::path& path) { openFile(path); };
    host.captureWarnings = [this](const std::filesystem::path& path, std::vector<std::string> warnings) {
      m_banner.addAgentWarnings(path, std::move(warnings));
    };
    host.wake = [renderer] { renderer->wake(); };
    host.requestRedraw = [this] { requestRedraw(); };
    host.saveSettings = [this] {
      if (m_options.persist) saveSettings();
    };
    host.showPanel = [this](const char* name) {
      if (PanelEntry* p = m_panels.find(name)) p->open = true;
      requestRedraw();
    };
    host.capturesChanged = [this] {
      if (PanelEntry* p = m_panels.find(kSessionExplorerPanelName)) {
        if (auto* explorer = dynamic_cast<SessionExplorerPanel*>(p->panel.get())) explorer->refresh();
      }
    };
    host.liveBegin = [this](const control::StartRequest& request) { return beginLive(request); };
    host.liveEvent = [this](const AgentEvent& event) { onLiveAgentEvent(event); };
    {
      LiveSessionOptions live;
      live.refreshMs = m_options.liveRefreshMs;
      live.windowNs =
          static_cast<uint64_t>(std::max<uint32_t>(m_options.liveWindowSeconds, 1)) * 1'000'000'000ull;
      live.beforeSnapshot = m_options.liveBeforeSnapshot;
      live.wake = [renderer] { renderer->wake(); };
      m_live = std::make_unique<LiveSession>(std::move(live));
    }
    m_capture = std::make_unique<CaptureController>(std::move(host), m_options.processLauncher);
    m_capture->session().setLiveNotify([this] { m_live->notify(); });
    m_panels.add(makeCapturePanel(*m_capture), false);  // opened when a capture starts or from the menu
    m_panels.add(makeFlightRecorderPanel(*m_capture), false);  // opened when a circular capture starts
    {
      LivePanelHost liveHost;
      liveHost.state = [this] { return liveUiState(); };
      liveHost.setPaused = [this](bool paused) { setLivePaused(paused); };
      liveHost.setFollow = [this](bool follow) { setLiveFollow(follow); };
      liveHost.saveLast = [this] { liveSaveLast(); };
      liveHost.stop = [this] { liveStop(); };
      m_panels.add(makeLivePanel(std::move(liveHost)), false);  // opened when a Live capture starts
    }
    SessionExplorerHost explorer;
    explorer.settings = &m_settings;
    explorer.saveSettings = [this] {
      if (m_options.persist) saveSettings();
    };
    explorer.openFile = [this](const std::filesystem::path& path) { openFile(path); };
    explorer.toast = [this](ToastLevel level, std::string text) { toast(level, std::move(text)); };
    explorer.wake = [renderer] { renderer->wake(); };
    explorer.launcher = m_capture->sharedLauncher();
    m_panels.add(makeSessionExplorerPanel(std::move(explorer)), false);  // opened from the View menu
  }
  registerBuiltinPanelShortcuts(m_shortcuts);
  m_shortcuts.add("Source", "Ctrl+F", "Search in the file (Source panel focused)");
  m_shortcuts.add("Source", "Enter / Shift+Enter, F3 / Shift+F3", "Next / previous match");
  m_shortcuts.add("Source", "Esc", "Close the search");
  m_shortcuts.add("Source", "Up / Down, PageUp / PageDown", "Move the selected row");
  m_shortcuts.add("Source", "Click on >", "Expand the instructions of a line (Mixed mode)");
  m_selection.setBlendScopes(m_settings.blendScopes);  // before the first subscriber: nobody to notify
  m_selectionSub = m_selection.subscribe([this](const SelectionState& state, SelectionField field) {
    // WP-54: the blend choice is a preference, whichever panel changed it.
    if (field == SelectionField::ViewOptions && m_settings.blendScopes != state.viewOptions.blendScopes) {
      m_settings.blendScopes = state.viewOptions.blendScopes;
      if (m_options.persist) saveSettings();
    }
    // WP-46: a panel asked for another panel to be shown (the panel itself takes the focus).
    if (field == SelectionField::PanelRequest) {
      if (PanelEntry* p = m_panels.find(state.panelRequest.name)) p->open = true;
    }
    const PanelContext context = panelContext();
    for (PanelEntry& e : m_panels.entries()) e.panel->onSelectionChanged(context, state, field);
  });
  registerCommands();
  applyPendingStyle();
  if (m_options.autoConnectAgent) m_capture->connectAtStartup();
  return true;
}

PanelContext App::panelContext() const {
  PanelContext c;
  c.document = m_document.get();
  c.selection = const_cast<SelectionBus*>(&m_selection);
  c.settings = &m_settings;
  c.mutableSettings = const_cast<Settings*>(&m_settings);
  c.saveSettingsFn = [](void* app) {
    App* a = static_cast<App*>(app);
    if (a->m_options.persist) a->saveSettings();
  };
  c.saveSettingsUser = const_cast<App*>(this);
  c.jobs = const_cast<JobQueue*>(&m_jobs);
  c.queryExecutor = m_queryExecutor.get();
  c.documentGeneration = m_documentGeneration;
  c.symbols = m_document ? m_document->symbols().get() : nullptr;
  c.symbolGeneration = m_symbolGeneration;
  c.memoryCeilingBytes = memoryCeiling();
  c.palette = m_palette;
  c.redrawFn = [](void* app) { static_cast<App*>(app)->requestRedraw(); };
  c.redrawUser = const_cast<App*>(this);
  return c;
}

void App::registerCommands() {
  const std::filesystem::path programDir = currentExecutablePath().parent_path();
  m_sampleTrace = installedSampleTrace(programDir);
  m_userGuide = installedUserGuide(programDir);
  m_commands.add({"file.open", "File: Open Trace...", "Ctrl+O", [this] {
                    std::filesystem::path start;
                    if (m_document) start = m_document->path().parent_path();
                    if (start.empty() && !m_settings.recentFiles.empty()) {
                      start = pathFromUtf8(m_settings.recentFiles.front()).parent_path();
                    }
                    m_fileBrowser.open(start);
                  }});
  m_commands.add({"file.close", "File: Close Trace", "", [this] { closeDocument(); }});
  m_commands.add({"app.quit", "File: Quit", "Ctrl+Q", [this] { requestQuit(); }});
  // Cycles System -> Light -> Dark -> System.
  m_commands.add({"view.theme.toggle", "View: Cycle Theme (System / Light / Dark)", "", [this] {
                    switch (m_settings.theme) {
                      case ThemeKind::System: setTheme(ThemeKind::Light); break;
                      case ThemeKind::Light: setTheme(ThemeKind::Dark); break;
                      case ThemeKind::Dark: setTheme(ThemeKind::System); break;
                    }
                  }});
  m_commands.add(
      {"view.scale.up", "View: Increase UI Scale", "", [this] { setUserScale(m_settings.uiScale * 1.1f); }});
  m_commands.add({"view.scale.down", "View: Decrease UI Scale", "",
                  [this] { setUserScale(m_settings.uiScale / 1.1f); }});
  m_commands.add({"view.scale.reset", "View: Reset UI Scale", "", [this] { setUserScale(1.0f); }});
  m_commands.add({"view.layout.reset", "View: Reset Layout", "", [this] { resetLayout(); }});
  m_commands.add({"stats.search", "Function Statistics: Search Functions", "Ctrl+F",
                  [this] { m_selection.requestPanel(kFunctionStatsPanelName); }});
  m_commands.add({"help.palette", "Help: Command Palette", "Ctrl+P", [this] { m_paletteRequested = true; }});
  m_commands.add({"help.shortcuts", "Help: Keyboard Shortcuts", "?", [this] { m_shortcutSheet.open(); }});
  if (!m_sampleTrace.empty())
    m_commands.add({"file.openSample", "File: Open Sample Trace", "", [this] { openFile(m_sampleTrace); }});
  if (!m_userGuide.empty())
    m_commands.add({"help.guide", "Help: User Guide", "F1", [this] { openUserGuide(); }});
  m_commands.add({"help.about", "Help: About Hotvane", "", [this] { m_aboutDialog.open(); }});
  m_commands.add({"capture.run", "Capture: Run Application...", "",
                  [this] { m_capture->openDialog(capture::CaptureMode::Launch); }});
  m_commands.add({"capture.attach", "Capture: Attach to Process...", "",
                  [this] { m_capture->openDialog(capture::CaptureMode::Attach); }});
  m_commands.add({"capture.system", "Capture: System Capture...", "",
                  [this] { m_capture->openDialog(capture::CaptureMode::System); }});
  m_commands.add({"capture.live", "Capture: Live...", "",
                  [this] { m_capture->openDialog(capture::CaptureMode::Launch, true); }});
  m_commands.add({"live.pause", "Live: Pause / Resume", "", [this] { setLivePaused(!m_live->paused()); }});
  m_commands.add({"live.follow", "Live: Follow", "", [this] { setLiveFollow(true); }});
  m_commands.add({"live.save", "Live: Save Last 30 s", "", [this] { liveSaveLast(); }});
  m_commands.add({"live.stop", "Live: Stop and Open Trace", "", [this] { liveStop(); }});
  m_commands.add({"capture.stop", "Capture: Stop", "", [this] { m_capture->stopCapture(); }});
  m_commands.add({"capture.cancel", "Capture: Cancel", "", [this] { m_capture->cancelCapture(); }});
  m_commands.add(
      {"capture.resume", "Capture: Resume Parked Launch", "", [this] { m_capture->resumeCapture(); }});
  m_commands.add({"capture.agent.start", "Capture: Start Agent", "",
                  [this] { m_capture->startAgent(m_capture->agentNeedsElevation()); }});
  m_commands.add(
      {"capture.agent.reconnect", "Capture: Reconnect to Agent", "", [this] { m_capture->reconnect(); }});
  m_commands.add({"capture.window", "Capture: Show Capture Window", "", [this] {
                    if (PanelEntry* p = m_panels.find(kCapturePanelName)) p->open = true;
                  }});
  m_commands.add({"capture.flightrecorder", "Capture: Show Flight Recorder", "", [this] {
                    if (PanelEntry* p = m_panels.find(kFlightRecorderPanelName)) p->open = true;
                  }});
  m_commands.add(
      {"capture.flushnow", "Capture: Flush Flight Recorder Now", "", [this] { m_capture->flushNow(); }});
  m_commands.add({"capture.explorer", "Capture: Show Session Explorer", "", [this] {
                    if (PanelEntry* p = m_panels.find(kSessionExplorerPanelName)) p->open = true;
                  }});
  m_commands.add({"symbols.addPath", "Symbols: Add Symbol Path...", "", [this] {
                    std::filesystem::path start;
                    if (!m_settings.symbolSearchPaths.empty())
                      start = pathFromUtf8(m_settings.symbolSearchPaths.back()).parent_path();
                    if (start.empty() && m_document) start = m_document->path().parent_path();
                    m_pathPicker.open(start);
                  }});
  m_commands.add({"symbols.retry", "Symbols: Retry Resolution", "", [this] { rerunSymbolResolution(); }});
}

void App::setTheme(ThemeKind theme) {
  m_settings.theme = theme;
  m_styleDirty = true;
}

void App::setUserScale(float scale) {
  m_settings.uiScale = std::clamp(scale, Settings::kMinUiScale, Settings::kMaxUiScale);
  m_styleDirty = true;
}

ColorScheme App::resolveScheme() const {
  return resolveTheme(m_settings.theme, m_osTheme ? m_osTheme->current() : ColorScheme::Dark);
}

void App::applyPendingStyle() {
  if (!m_styleDirty && resolveScheme() == m_scheme) return;
  m_styleDirty = false;
  m_scheme = resolveScheme();
  m_palette = &paletteFor(m_scheme);
  const float scale = effectiveUiScale(m_renderer->dpiScale(), m_settings.uiScale);
  applyTheme(m_scheme, scale);
  m_renderer->setFontScale(scale);
}

void App::saveSettings() {
  if (m_settingsPath.empty()) return;
  const Result<void> r = m_settings.save(m_settingsPath);
  if (!r.ok()) HOTVANE_LOG_WARN("settings: save failed: {}", r.error().toString());
}

void App::notifyDocumentChanged() {
  for (PanelEntry& e : m_panels.entries()) e.panel->onDocumentChanged(m_document.get());
  m_renderer->setWindowTitle(m_document ? "Hotvane - " + pathToUtf8(m_document->path().filename())
                                        : std::string("Hotvane"));
}

// WP-67: scans the symbol search paths (directory listings and `*.symbols.json` reads) off the UI thread.
struct SymbolSetupRun {
  std::shared_ptr<symbols::SymbolService> service;
  const Document* document = nullptr;  // the run is joined before its document is closed or replaced
  std::atomic<bool> cancel{false};
  std::atomic<bool> ready{false};
  SymbolPathReport report;  // written by the thread before `ready`
  std::thread thread;
  ~SymbolSetupRun() {
    cancel.store(true);
    if (thread.joinable()) thread.join();
  }
};

void App::finishSymbolSetup() {
  std::unique_ptr<SymbolSetupRun> run = std::move(m_symbolSetup);
  if (!run) return;
  if (run->thread.joinable()) run->thread.join();
  m_symbolPathProblems = run->report.problems;
  constexpr size_t kMaxToasted = 3;
  for (size_t i = 0; i < m_symbolPathProblems.size() && i < kMaxToasted; ++i) {
    HOTVANE_LOG_WARN("symbols: search path: {}", m_symbolPathProblems[i]);
    toast(ToastLevel::Warning, "Symbol path: " + m_symbolPathProblems[i]);
  }
  if (m_symbolPathProblems.size() > kMaxToasted)
    toast(ToastLevel::Warning, "... and " + std::to_string(m_symbolPathProblems.size() - kMaxToasted) +
                                   " more symbol path problems (see the Symbols panel)");
  // The service reaches the document (and so analysis snapshots on other threads) only now, right before
  // resolveAllAsync: its setup phase must not overlap the const lookups of running queries.
  if (!run->report.cancelled && m_document && m_document.get() == run->document) {
    m_document->setSymbols(run->service);
    beginSymbolResolve(*m_document);
  }
}

bool App::pumpSymbolEvents() {
  bool setupFinished = false;
  if (m_symbolSetup && m_symbolSetup->ready.load(std::memory_order_acquire)) {
    finishSymbolSetup();
    setupFinished = true;
  }
  if (setupFinished) {
    ++m_symbolGeneration;
    requestRedraw();
  }
  if (!m_symbolMailbox || !m_symbolMailbox->dirty.exchange(false)) return setupFinished;
  size_t delivered = 0;
  {
    const std::lock_guard<std::mutex> lock(m_symbolMailbox->mutex);
    delivered = m_symbolMailbox->events.size();
    m_symbolMailbox->events.clear();
  }
  if (delivered == 0) return setupFinished;
  ++m_symbolGeneration;
  requestRedraw();
  return true;
}

void App::startSymbolResolution(Document& document) {
  std::filesystem::path cacheDir = pathFromUtf8(m_settings.cacheDir);
  if (cacheDir.empty()) cacheDir = defaultSymbolCacheDir();
  auto service = std::make_shared<symbols::SymbolService>(
      m_settings.symbolServers, cacheDir, m_adoptSource ? m_adoptSource->sharedStrings() : nullptr);
#if HOTVANE_PLATFORM_WINDOWS && HOTVANE_HAVE_DIA
  symbols::registerDiaProvider(*service);  // PDBs through DIA; .symbols.json sidecars keep working
#endif
#if HOTVANE_PLATFORM_LINUX && HOTVANE_HAVE_LIBDW
  symbols::registerDwarfProvider(
      *service);  // ELF debug files through libdw; .symbols.json sidecars keep working
#endif
  // Developer convenience (and the test fixtures): a "<trace>.symbols.json" next to the trace is registered
  // as the symbol file of the modules it describes, ahead of the locator.
  std::filesystem::path sidecar = document.path();
  sidecar.replace_extension(".symbols.json");
  std::error_code ec;
  if (std::filesystem::is_regular_file(sidecar, ec)) {
    const Result<void> added = service->addSymbolFileOverride(sidecar);
    if (!added.ok()) HOTVANE_LOG_WARN("symbols: {}: {}", pathToUtf8(sidecar), added.error().toString());
  }
  if (m_options.configureSymbols) m_options.configureSymbols(*service);
  m_symbolMailbox = std::make_shared<SymbolMailbox>();
  IRenderer* renderer = m_renderer.get();
  m_symbolMailbox->wake = [renderer] { renderer->wake(); };
  m_symbolPathProblems.clear();
  m_symbolSetup.reset();         // joins a worker of an earlier run
  document.setSymbols(nullptr);  // until the new service is attached (snapshots keep an old one alive)
  // WP-48: explicit symbol search paths from the Symbols panel / settings. WP-67: scanning them (a directory
  // listing and one JSON read per `*.symbols.json`) runs on a worker; the modules are resolved when it is
  // done. Until then the new service stays private to the run (the document has none meanwhile), so no
  // analysis thread can call into it while resolveAllAsync sets it up. Nothing else reads what the worker
  // writes (the overrides and the locator).
  if (m_settings.symbolSearchPaths.empty()) {
    document.setSymbols(service);
    beginSymbolResolve(document);
    return;
  }
  auto run = std::make_unique<SymbolSetupRun>();
  run->service = service;
  run->document = &document;
  SymbolSetupRun* raw = run.get();
  run->thread = std::thread([raw, service, paths = m_settings.symbolSearchPaths,
                             servers = m_settings.symbolServers, cacheDir, renderer] {
    SymbolPathOptions options;
    options.cancel = &raw->cancel;
    raw->report = applySymbolSearchPaths(*service, paths, servers, cacheDir, options);
    raw->ready.store(true, std::memory_order_release);
    renderer->wake();
  });
  m_symbolSetup = std::move(run);
}

void App::beginSymbolResolve(Document& document) {
  const std::shared_ptr<symbols::SymbolService>& service = document.symbols();
  if (!service) return;
  auto mailbox = m_symbolMailbox;
  if (m_adoptSource) {  // WP-68: take over what the preview's run finished
    service->adoptRun(*m_adoptSource);
    m_adoptSource.reset();
  }
  // The const overload never writes the model (Module::state is written only by the non-const overload's
  // waitAll()); module states are read with SymbolService::moduleState().
  service->resolveAllAsync(document.model(), [mailbox](ModuleIdx module, symbols::SymbolState state) {
    const std::lock_guard<std::mutex> lock(mailbox->mutex);
    mailbox->events.emplace_back(module, state);
    mailbox->dirty.store(true);
    if (mailbox->wake) mailbox->wake();
  });
}

// ---- WP-64: memory ceiling ----
uint64_t App::memoryCeiling() const {
  if (m_options.memoryCeilingBytes != 0) return m_options.memoryCeilingBytes;
  return memoryCeilingBytes(m_settings.memoryCeilingPercent, physicalMemoryBytes());
}

void App::setMemoryCeilingPercent(uint32_t percent) {
  m_settings.memoryCeilingPercent =
      percent == 0 ? 0u : std::clamp<uint32_t>(percent, Settings::kMinMemoryCeilingPercent, 100u);
  if (m_options.persist) saveSettings();
  checkMemory();
}

void App::checkMemory() {
  m_lastMemoryCheck = Clock::now();
  if (!m_document) return;
  if (m_memoryGeneration != m_documentGeneration) {  // a new document: new numbers, nothing degraded yet
    m_memoryGeneration = m_documentGeneration;
    m_memoryModelBytes = m_document->model().residentBytes();
    // WP-65b: the next snapshot of a live capture is the same document to the user: keep what was degraded
    // (resetting it every 500 ms would repeat the toasts).
    if (!(m_document->isLive() && m_memoryWasLive)) m_memory.reset();
    m_memoryWasLive = m_document->isLive();
  }
  timeline::TimelineWidget* widget = nullptr;
  if (PanelEntry* entry = m_panels.find(ThreadsTimelinePanel::kName)) {
    if (auto* panel = dynamic_cast<ThreadsTimelinePanel*>(entry->panel.get())) widget = &panel->widget();
  }
  const Document& document = *m_document;
  MemorySources sources;
  sources.modelBytes = [this] { return m_memoryModelBytes; };
  sources.lodBytes = [widget] { return widget ? static_cast<uint64_t>(widget->lodBytes()) : uint64_t{0}; };
  sources.cacheBytes = [&document] { return static_cast<uint64_t>(document.analysis().cacheBytes()); };
  sources.trimLod = [widget](uint64_t bytes) {
    return widget ? static_cast<uint64_t>(widget->trimLod(static_cast<size_t>(bytes))) : uint64_t{0};
  };
  sources.limitCaches = [&document](uint64_t budget) {
    document.analysis().setCacheBudget(static_cast<size_t>(budget));
  };
  if (m_memory.update(sources, memoryCeiling())) {
    const MemoryStatus& status = m_memory.status();
    HOTVANE_LOG_WARN("memory: {}", status.message);
    toast(ToastLevel::Warning, status.message);
    m_banner.addNotice(CaptureWarningKind::MemoryDegraded, status.message);
  }
}

void App::toast(ToastLevel level, std::string text) {
  m_toasts.push(level, std::move(text));
  requestRedraw();
}

void App::rerunSymbolResolution() {
  if (!m_document) return;
  if (m_document->isLive() && m_live->active()) {
    // WP-65b: the live worker starts a new symbol service at its next snapshot. (An ended live document is
    // static: it is resolved like a file document below.)
    m_live->reconfigureSymbols(liveSymbolsConfig());
    ++m_symbolGeneration;
    requestRedraw();
    return;
  }
  m_symbolSetup.reset();  // WP-67: joins the search-path worker (cancel() below must not overlap it)
  m_adoptSource.reset();  // a rerun (new search path, Retry) resolves everything again
  // Stop the old run first: snapshots and in-flight queries may keep the old service alive, and its workers
  // would otherwise keep loading providers alongside the new run. cancel() keeps lookups usable.
  if (const std::shared_ptr<symbols::SymbolService>& old = m_document->symbols()) old->cancel();
  startSymbolResolution(*m_document);  // fresh service; the old one is released once nobody holds it
  ++m_symbolGeneration;
  requestRedraw();
}

bool App::addSymbolPath(const std::filesystem::path& path, std::string& error) {
  const Result<void> valid = validateSymbolPath(path);
  if (!valid.ok()) {
    error = valid.error().toString();
    toast(ToastLevel::Error, "Cannot add symbol path: " + error);
    return false;
  }
  std::error_code ec;
  const std::filesystem::path absolute = std::filesystem::absolute(path, ec);
  m_settings.addSymbolSearchPath(pathToUtf8(ec ? path : absolute));
  if (m_options.persist) saveSettings();
  toast(ToastLevel::Info,
        "Added symbol path " + pathToUtf8(path) + (m_document ? "; resolving symbols again" : ""));
  rerunSymbolResolution();
  return true;
}

bool App::addSymbolServer(const std::string& server, std::string& error) {
  const size_t first = server.find_first_not_of(" \t"), last = server.find_last_not_of(" \t");
  const std::string s = first == std::string::npos ? std::string() : server.substr(first, last - first + 1);
  std::error_code ec;
  const bool url =
      (s.rfind("https://", 0) == 0 && s.size() > 8) || (s.rfind("http://", 0) == 0 && s.size() > 7);
  if (!url && !std::filesystem::is_directory(pathFromUtf8(s), ec)) {
    error = "enter a URL that starts with https:// or http://, or an existing symbol store directory";
    return false;
  }
  if (!m_settings.addSymbolServer(s)) return true;  // already there
  if (m_options.persist) saveSettings();
  toast(ToastLevel::Info, "Added symbol server " + s + (m_document ? "; resolving symbols again" : ""));
  rerunSymbolResolution();
  return true;
}

void App::removeSymbolPath(const std::string& path) {
  if (std::erase(m_settings.symbolSearchPaths, path) == 0) return;
  if (m_options.persist) saveSettings();
  rerunSymbolResolution();
}

void App::removeSymbolServer(const std::string& server) {
  if (std::erase(m_settings.symbolServers, server) == 0) return;
  if (m_options.persist) saveSettings();
  rerunSymbolResolution();
}

// WP-67: the old model's ThreadIdx -> the new model's, by (pid, tid); null when every index maps to itself.
// A thread the new model lacks maps to an invalid index. Like TraceModel::tidToThread, the first thread of a
// (pid, tid) pair wins.
std::function<ThreadIdx(ThreadIdx)> threadMapBetween(const model::TraceModel& from,
                                                     const model::TraceModel& to) {
  std::unordered_map<uint64_t, ThreadIdx> byId;
  byId.reserve(to.threads.size());
  for (size_t i = 0; i < to.threads.size(); ++i)
    byId.emplace((static_cast<uint64_t>(to.threads[i].pid) << 32) | to.threads[i].tid,
                 ThreadIdx(static_cast<uint32_t>(i)));
  auto table = std::make_shared<std::vector<ThreadIdx>>(from.threads.size());
  bool identity = true;
  for (size_t i = 0; i < from.threads.size(); ++i) {
    const auto it = byId.find((static_cast<uint64_t>(from.threads[i].pid) << 32) | from.threads[i].tid);
    (*table)[i] = it == byId.end() ? ThreadIdx() : it->second;
    if ((*table)[i] != ThreadIdx(static_cast<uint32_t>(i))) identity = false;
  }
  if (identity) return nullptr;
  return [table](ThreadIdx t) { return t.get() < table->size() ? (*table)[t.get()] : ThreadIdx(); };
}

void App::onDocumentLoaded(std::shared_ptr<Document> document) {
  // Another trace opened (typically the final trace of the live capture): leave live mode.
  if (m_livePhase != LivePhase::None && !document->isLive()) closeLive();
  // The complete document of a stream replaces its preview: the user's selection stays.
  const bool continuation =
      m_document && document->streamId() != 0 && m_document->streamId() == document->streamId();
  // WP-68: the complete document of a stream gets a fresh SymbolService that adopts the finished modules of
  // the preview's (SymbolService::adoptRun): modules whose record is identical keep their providers and are
  // not located or loaded again; only the new model's frames are resolved through them. The new service
  // shares the preview's string table, so results of both agree on every StringIdx. If the preview's run is
  // still going, adoptRun() cancels it and takes what it finished.
  std::shared_ptr<symbols::SymbolService> previousSymbols =
      continuation ? m_document->symbols() : std::shared_ptr<symbols::SymbolService>();
  m_symbolMailbox.reset();
  m_symbolSetup.reset();
  // WP-67: the complete model can number the threads differently from the preview (a thread without a
  // ThreadRec that only the later chunks mention): the kept selection is mapped by pid/tid.
  std::function<ThreadIdx(ThreadIdx)> threadMap;
  if (continuation) threadMap = threadMapBetween(m_document->model(), document->model());
  // The preview's workers read its model's frame table: stop them (cancel() joins them and keeps finished
  // modules adoptable) before the preview document, and with it that model, can be freed.
  if (previousSymbols) previousSymbols->cancel();
  m_document = std::move(document);
  ++m_documentGeneration;
  ++m_symbolGeneration;
  m_adoptSource = std::move(previousSymbols);
  startSymbolResolution(*m_document);
  m_lastError.clear();
  if (!continuation) {
    m_selection.clear();
  } else if (threadMap) {
    m_selection.remapThreads(threadMap);
  }
  m_settings.addRecentFile(pathToUtf8(std::filesystem::absolute(m_document->path())));
  if (m_options.persist) saveSettings();
  notifyDocumentChanged();
}

void App::closeDocument() {
  if (!m_document) return;
  if (m_document->isLive()) closeLive();
  // Closing the preview of a trace that is still loading abandons the load.
  if (m_openJob != 0 && m_document->streamId() != 0 && m_document->streamId() == m_openStream)
    m_jobs.cancel(m_openJob);
  m_symbolSetup.reset();
  m_adoptSource.reset();
  m_document.reset();  // joins the symbol workers before the model can go away
  m_symbolMailbox.reset();
  ++m_documentGeneration;
  ++m_symbolGeneration;
  m_selection.clear();
  notifyDocumentChanged();
}

// WP-64: the previews of a streaming load, handed from the loading job to the main thread.
struct StreamMailbox {
  std::mutex mutex;
  std::shared_ptr<const model::TraceModel> preview;  // the newest preview the main thread has not taken yet
  uint64_t stream = 0;
  std::filesystem::path path;
};

void App::openFile(const std::filesystem::path& path) {
  if (m_openJob != 0) m_jobs.cancel(m_openJob);  // a new open supersedes the load in flight
  using Loaded = std::optional<Result<model::TraceModel>>;
  auto loaded = std::make_shared<Loaded>();
  m_lastError.clear();
  m_redrawFrames = std::max(m_redrawFrames, 3);
  // Big files open in stages (WP-64): a preview of the first part of the capture is shown while the rest
  // loads.
  std::error_code sizeError;
  const uint64_t fileBytes = std::filesystem::file_size(path, sizeError);
  const bool streaming = m_options.streamingLoad && !sizeError && fileBytes >= m_options.streamMinFileBytes &&
                         !m_options.streamStages.empty();
  auto mailbox = std::make_shared<StreamMailbox>();
  mailbox->stream = ++m_streamCounter;
  mailbox->path = path;
  m_stream = mailbox;
  m_openStream = mailbox->stream;
  const std::vector<double> stages = m_options.streamStages;
  const std::function<void()> gate = m_options.streamGate;
  m_openJob = m_jobs.submit(
      "Loading " + pathToUtf8(path.filename()),
      [path, loaded, mailbox, streaming, stages, gate](JobContext& ctx) {
        model::LoadOptions options;
        options.cancel = ctx.cancelFlag();
        auto progress = [&ctx](float f) { ctx.setProgress(f); };
        // The timeline and the analysis queries need the thread state intervals (WP-31); build them while the
        // model is still mutable, before it is shared as const.
        auto buildStates = [&ctx](model::TraceModel& m) {
          if (ctx.cancelled()) return;
          const Result<void> states = analysis::buildThreadStates(m);
          if (!states.ok()) HOTVANE_LOG_WARN("thread states: {}", states.error().toString());
        };
        if (streaming) {
          loaded->emplace(model::TraceModel::loadProgressive(
              path, options, stages,
              [&](model::TraceModel&& preview) {
                buildStates(preview);
                if (ctx.cancelled()) return;
                auto shared = std::make_shared<const model::TraceModel>(std::move(preview));
                {
                  const std::lock_guard<std::mutex> lock(mailbox->mutex);
                  mailbox->preview = std::move(shared);
                }
                if (gate) gate();
              },
              progress));
        } else {
          loaded->emplace(model::TraceModel::load(path, options, progress));
        }
        if (loaded->has_value() && (*loaded)->ok()) buildStates((*loaded)->value());
      },
      [this, path, loaded, mailbox](JobQueue::JobId id, JobOutcome outcome) {
        if (id != m_openJob) return;  // superseded by a newer open
        m_openJob = 0;
        if (m_stream == mailbox) m_stream.reset();
        if (outcome == JobOutcome::Cancelled || !loaded->has_value()) return;
        Result<model::TraceModel>& r = **loaded;
        if (!r.ok()) {
          m_lastError = "Cannot open " + pathToUtf8(path) + ": " + r.error().toString();
          HOTVANE_LOG_ERROR("{}", m_lastError);
          if (m_document && m_document->streamId() == mailbox->stream) closeDocument();  // the preview of it
          toast(ToastLevel::Error, m_lastError);
          return;
        }
        auto model = std::make_shared<const model::TraceModel>(std::move(r).value());
        auto document = std::make_shared<Document>(path, std::move(model));
        document->setStreamId(mailbox->stream);
        onDocumentLoaded(std::move(document));
      });
}

// Takes the newest preview of the loading job, if any, and shows it (the complete document replaces it
// later).
void App::pumpStream() {
  if (!m_stream || m_openJob == 0) return;
  std::shared_ptr<const model::TraceModel> preview;
  {
    const std::lock_guard<std::mutex> lock(m_stream->mutex);
    preview = std::move(m_stream->preview);
  }
  if (!preview) return;
  // WP-67: a preview published before the load was cancelled (the job is cancelled, or a newer open took
  // over) is not shown: the user abandoned that load.
  if (m_stream->stream != m_openStream || m_jobs.cancelRequested(m_openJob)) return;
  auto document = std::make_shared<Document>(m_stream->path, preview);
  document->setStreamId(m_stream->stream);
  onDocumentLoaded(std::move(document));
  const model::LoadStatus& status = preview->loadStatus;
  const double hz = static_cast<double>(std::max<uint64_t>(preview->header.clock_frequency_hz, 1));
  char text[160];
  std::snprintf(
      text, sizeof text, "Showing the first %.1f s of %.1f s while the rest of the trace loads (%.0f%%)",
      static_cast<double>(preview->header.end_ts - preview->header.start_ts) / hz,
      static_cast<double>(status.fullEndTs - preview->header.start_ts) / hz, status.fraction() * 100.0);
  toast(ToastLevel::Info, text);
}

// ---- WP-65b: live view ----

timeline::TimelineWidget* App::timelineWidget() {
  if (PanelEntry* entry = m_panels.find(ThreadsTimelinePanel::kName)) {
    if (auto* panel = dynamic_cast<ThreadsTimelinePanel*>(entry->panel.get())) return &panel->widget();
  }
  return nullptr;
}

LiveSymbolsConfig App::liveSymbolsConfig() {
  LiveSymbolsConfig config;
  config.servers = m_settings.symbolServers;
  config.cacheDir = pathFromUtf8(m_settings.cacheDir);
  if (config.cacheDir.empty()) config.cacheDir = defaultSymbolCacheDir();
  config.searchPaths = m_settings.symbolSearchPaths;
  config.configure = m_options.configureSymbols;
  config.frameEpochIntervalMs = m_options.liveFrameEpochMs;
  // Module results reach the UI the way a file document's do: through the symbol mailbox, which bumps the
  // symbol generation (panels re-query with the new function keys).
  auto mailbox = m_symbolMailbox;
  IRenderer* renderer = m_renderer.get();
  config.onModule = [mailbox, renderer](ModuleIdx module, symbols::SymbolState state) {
    {
      const std::lock_guard<std::mutex> lock(mailbox->mutex);
      mailbox->events.emplace_back(module, state);
    }
    mailbox->dirty.store(true);
    renderer->wake();
  };
  return config;
}

std::shared_ptr<model::LiveModel> App::beginLive(const control::StartRequest&) {
  closeLive();
  m_liveSwaps = 0;
  m_liveError.clear();
  m_livePhase = LivePhase::Waiting;
  m_liveStream = ++m_streamCounter;
  m_live->setStreamId(m_liveStream);
  m_symbolMailbox = std::make_shared<SymbolMailbox>();
  if (timeline::TimelineWidget* widget = timelineWidget()) widget->setFollow(true);
  if (PanelEntry* p = m_panels.find(kLivePanelName)) p->open = true;
  requestRedraw();
  return m_live->begin(liveSymbolsConfig());
}

void App::onLiveAgentEvent(const AgentEvent& event) {
  if (m_livePhase == LivePhase::None) return;
  switch (event.kind) {
    case AgentEventKind::LiveEnded:
      if (m_livePhase == LivePhase::Waiting || m_livePhase == LivePhase::Running)
        m_livePhase = LivePhase::Ended;
      m_live->markEnded();
      break;
    case AgentEventKind::LiveFailed:
      m_livePhase = LivePhase::Failed;
      m_liveError = event.message;
      m_live->markEnded();
      break;
    case AgentEventKind::CommandFailed:
      // The agent refused the start: there will be no live capture.
      if (event.command == "start" && m_livePhase == LivePhase::Waiting && m_liveSwaps == 0) closeLive();
      break;
    default: break;
  }
}

void App::closeLive() {
  if (m_livePhase == LivePhase::None && !m_live->active()) return;
  m_capture->session().stopLiveFeed();
  m_capture->session().setLiveModel(nullptr);
  m_live->close();
  m_livePhase = LivePhase::None;
  m_liveError.clear();
}

void App::swapLiveDocument(std::shared_ptr<Document> document) {
  const bool continuation =
      m_document && m_document->isLive() && m_document->streamId() == document->streamId();
  if (!continuation) {
    m_symbolSetup.reset();
    m_adoptSource.reset();
  }
  // The new document replaces the old one; the old one's queries are cancelled when it is destroyed. Threads
  // with nothing in the window are left out of a snapshot (pruneIdleThreads), so a thread's index can differ
  // from the previous snapshot's: the selection follows its threads by (pid, tid).
  std::function<ThreadIdx(ThreadIdx)> threadMap;
  if (continuation) threadMap = threadMapBetween(m_document->model(), document->model());
  m_document = std::move(document);
  ++m_documentGeneration;
  if (!continuation) {
    ++m_symbolGeneration;
    m_selection.clear();
  } else if (threadMap) {
    m_selection.remapThreads(threadMap);
  }
  m_lastError.clear();
  notifyDocumentChanged();
  requestRedraw();
}

void App::pumpLive() {
  if (m_livePhase == LivePhase::None || !m_live->active()) return;
  std::shared_ptr<LivePublished> bundle = m_live->take();
  if (!bundle) return;
  auto document = std::make_shared<Document>(std::filesystem::path("Live capture"), bundle->model);
  document->setStreamId(m_liveStream);
  document->setLive(bundle->info);
  document->setPrebuiltLod(bundle->lod);
  document->setSymbols(bundle->symbols);
  swapLiveDocument(std::move(document));
  ++m_liveSwaps;
  if (m_livePhase == LivePhase::Waiting) m_livePhase = LivePhase::Running;
  if (bundle->info.ended) {
    // The last snapshot of the capture: from here on the document is static. Free the LiveModel (its window
    // and tables) and stop the worker; the document keeps what it needs.
    m_capture->session().setLiveModel(nullptr);
    m_live->close();
  }
}

void App::setLivePaused(bool paused) {
  if (m_livePhase == LivePhase::None) return;
  m_live->setPaused(paused);
  requestRedraw();
}

void App::setLiveFollow(bool follow) {
  if (timeline::TimelineWidget* widget = timelineWidget()) widget->setFollow(follow);
  requestRedraw();
}

void App::liveSaveLast() {
  m_capture->flushSeconds(static_cast<int>(m_options.liveWindowSeconds));
}

void App::liveStop() {
  m_capture->stopCaptureAndOpen();
}

LiveUiState App::liveUiState() {
  LiveUiState s;
  using Phase = LiveUiState::Phase;
  switch (m_livePhase) {
    case LivePhase::None: return s;
    case LivePhase::Waiting: s.phase = Phase::Waiting; break;
    case LivePhase::Running: s.phase = Phase::Running; break;
    case LivePhase::Ended: s.phase = Phase::Ended; break;
    case LivePhase::Failed: s.phase = Phase::Failed; break;
  }
  s.paused = m_live->paused();
  const LiveFeedStatus feed = m_capture->session().liveStatus();
  s.gaps = feed.gaps;
  s.resubscribes = feed.resubscribes;
  s.corruptBatches = feed.corruptBatches;
  switch (feed.state) {
    case LiveFeedStatus::State::Off: s.feedState = "off"; break;
    case LiveFeedStatus::State::Subscribing: s.feedState = "subscribing"; break;
    case LiveFeedStatus::State::Streaming: s.feedState = "streaming"; break;
    case LiveFeedStatus::State::Resyncing: s.feedState = "resynchronising"; break;
    case LiveFeedStatus::State::Ended: s.feedState = "ended"; break;
    case LiveFeedStatus::State::Failed: s.feedState = "failed"; break;
  }
  s.error = m_liveError.empty() ? feed.error : m_liveError;
  const AgentSnapshot agent = m_capture->session().snapshot();
  const bool capturing =
      agent.connection == ConnectionState::Connected && agent.phase == AgentPhase::Capturing;
  s.canStop = capturing;
  s.canSave = capturing && agent.circularMb > 0;
  if (!s.canSave) {
    s.saveHint = !capturing
                     ? "The capture is not running."
                     : "Only a circular capture can save its last 30 s: start it with a circular buffer "
                       "(Capture > Live... > Circular buffer).";
  }
  if (m_document && m_document->isLive()) {
    const model::TraceModel& model = m_document->model();
    const LiveSnapshotInfo& info = m_document->live();
    const double hz = static_cast<double>(std::max<uint64_t>(model.header.clock_frequency_hz, 1));
    s.windowSeconds = static_cast<double>(model.header.end_ts - model.header.start_ts) / hz;
    s.samples = info.samplesInWindow;
    s.threads = static_cast<uint32_t>(model.threads.size());
    s.droppedLive = info.droppedLive;
    s.shownGeneration = info.generation;
    if (!agent.remote && info.newestSampleTs != 0) {
      if (const auto now = LiveSession::localTraceTicks(model); now && *now >= info.newestSampleTs) {
        const double latency = static_cast<double>(*now - info.newestSampleTs) / hz;
        if (latency < 3600.0) s.latencyS = latency;
      }
    }
    if (timeline::TimelineWidget* widget = timelineWidget()) {
      s.followAvailable = widget->hasDocument();
      s.following = widget->following();
    }
  }
  s.receivedGeneration = s.shownGeneration;
  if (const std::shared_ptr<model::LiveModel> model = m_live->model())
    s.receivedGeneration = model->generation();
  const LiveSessionStats stats = m_live->stats();
  s.swaps = m_liveSwaps;
  s.buildMs = stats.lastTotalMs;
  s.symbolEpochs = stats.symbols.epochs;
  s.symbolModulesLoaded = stats.symbols.modulesLoaded;
  return s;
}

bool App::frame(int waitMs) {
  const PlatformEvents events = m_renderer->pollEvents(waitMs);
  if (events.quit) m_quit = true;
  if (events.hadInput) m_redrawFrames = std::max(m_redrawFrames, 3);
  for (const std::string& dropped : events.droppedFiles) openFile(pathFromUtf8(dropped));
  m_jobs.pump();
  pumpStream();
  pumpSymbolEvents();
  m_capture->pump();
  pumpLive();
  if (m_document && (m_options.memoryCheckMs <= 0 || m_memoryGeneration != m_documentGeneration ||
                     Clock::now() - m_lastMemoryCheck >= std::chrono::milliseconds(m_options.memoryCheckMs)))
    checkMemory();

  demoSelect();
  applyPendingStyle();
  m_renderer->beginFrame();
  drawUi();
  m_renderer->endFrame();
  ++m_frameCount;

  const ImGuiIO& io = ImGui::GetIO();
  if (m_redrawFrames > 0) --m_redrawFrames;
  if (io.WantTextInput || m_paletteOpen || m_fileBrowser.isOpen() || m_pathPicker.isOpen() ||
      m_shortcutSheet.isOpen() || m_aboutDialog.isOpen() || !m_toasts.empty())
    m_redrawFrames = std::max(m_redrawFrames, 1);
  return !m_quit;
}

int App::run() {
  const auto framePeriod = std::chrono::microseconds(1000000 / std::max(1, m_options.targetFps));
  while (!m_quit) {
    const auto start = Clock::now();
    const bool busy =
        m_jobs.activeCount() > 0 || m_redrawFrames > 0 || m_capture->hasPending() || m_live->hasPublished();
    if (busy || !m_options.pacing) {
      frame(0);
    } else {
      // Idle: block on events instead of rendering continuously.
      const PlatformEvents events = m_renderer->pollEvents(m_options.idleTimeoutMs);
      if (events.quit) m_quit = true;
      // The agent's events wake the loop; a running capture redraws its timer every idle timeout.
      const bool captureWork = m_capture->hasPending() || m_capture->active() || m_live->hasPublished();
      if (pumpSymbolEvents() || captureWork || themeChanged()) frame(0);
      if (events.hadInput || !events.droppedFiles.empty()) {
        m_redrawFrames = 3;
        for (const std::string& dropped : events.droppedFiles) openFile(pathFromUtf8(dropped));
        frame(0);
      }
    }
    if (m_options.pacing) {
      const auto end = start + framePeriod;
      if (Clock::now() < end) std::this_thread::sleep_until(end);
    }
  }
  return 0;
}

int App::runSelfTest(const std::filesystem::path& path, int frames, std::ostream& out) {
  openFile(path);
  while (m_openJob != 0) {
    frame(0);
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  if (!m_document) {
    out << "selftest: FAILED " << (m_lastError.empty() ? "trace did not load" : m_lastError) << '\n';
    return 1;
  }
  for (int i = 0; i < frames; ++i) frame(0);
  const model::TraceModel& m = m_document->model();
  out << "selftest: OK file=" << pathToUtf8(path.filename()) << " threads=" << m.threads.size()
      << " samples=" << m_document->totalSamples() << " modules=" << m.modules.size() << " frames=" << frames
      << '\n';
  return 0;
}

void App::drawUi() {
  const ImGuiIO& io = ImGui::GetIO();
  if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_P)) m_paletteRequested = true;
  if (!m_userGuide.empty() && ImGui::IsKeyPressed(ImGuiKey_F1, false)) openUserGuide();
  if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_O)) m_commands.run("file.open");
  if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_Q)) requestQuit();
  // Ctrl+F opens the Function Statistics search, but never steals the keys from a text field.
  // A focused Source panel keeps the key for its own search (WP-45).
  bool sourceOwnsFind = false;
  for (const PanelEntry& e : m_panels.entries()) {
    if (const auto* source = dynamic_cast<const SourcePanel*>(e.panel.get()))
      sourceOwnsFind = e.open && source->wantsFindShortcut();
  }
  if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_F) && !io.WantTextInput && !m_paletteOpen &&
      m_document && !sourceOwnsFind) {
    m_commands.run("stats.search");
  }

  drawMenuBar();
  drawSessionTabs();
  m_banner.update(m_document.get(), m_documentGeneration);
  m_banner.draw();
  drawStatusBar();
  updateDockLayout();
  ImGui::DockSpaceOverViewport(0, ImGui::GetMainViewport(), ImGuiDockNodeFlags_PassthruCentralNode);

  const PanelContext context = panelContext();
  for (PanelEntry& e : m_panels.entries()) {
    if (!e.open) continue;
    // A panel opened into a layout that was loaded from imgui.ini docks next to its slot's anchor panel
    // instead of floating over the timeline (a no-op when the window already has saved settings).
    if (const ImGuiID target = dockTargetFor(e.panel->name()))
      ImGui::SetNextWindowDockID(target, ImGuiCond_FirstUseEver);
    // Opened later (View menu, command): bring it to the front of its tab group instead of leaving it as a
    // hidden tab behind the panel that was showing.
    if (!e.notifiedOpen && m_frameCount > 0) ImGui::SetNextWindowFocus();
    e.panel->draw(context, &e.open);
  }

  // Tell panels that were opened or closed since the last frame (window X, View menu, commands).
  for (PanelEntry& e : m_panels.entries()) {
    if (e.open != e.notifiedOpen) {
      e.notifiedOpen = e.open;
      e.panel->onVisibilityChanged(e.open);
    }
  }

  m_capture->draw();
  if (auto chosen = m_fileBrowser.draw()) openFile(*chosen);
  if (auto chosen = m_pathPicker.draw()) {
    std::string error;
    addSymbolPath(*chosen, error);
  }
  drawCommandPalette();
  m_shortcutSheet.draw(m_commands, m_shortcuts,
                       io.WantTextInput || m_paletteOpen || m_fileBrowser.isOpen() || m_pathPicker.isOpen());
  m_aboutDialog.draw();
  m_toasts.draw();
}

void App::updateDockLayout() {
  // Runs after the menu bar, banner and status bar took their strips (so the work area is what is left for
  // the dockspace) and before DockSpaceOverViewport and the panels.
  const ImGuiViewport* viewport = ImGui::GetMainViewport();
  const ImGuiID dockspace = mainDockspaceId(viewport);
  // The work area this frame's side bars (menu bar, session tabs, status bar) leave: viewport->WorkSize only
  // reflects them from the next frame on, which would size the first layout too big by their height.
  const ImVec2 workSize = static_cast<const ImGuiViewportP*>(viewport)->GetBuildWorkRect().GetSize();
  std::vector<std::string> names, openNames;
  for (const PanelEntry& e : m_panels.entries()) {
    names.emplace_back(e.panel->name());
    if (e.open) openNames.emplace_back(e.panel->name());
  }
  if (!m_layoutChecked) {
    // First frame only: the ini file is loaded by now. A layout saved by this version is never replaced; one
    // saved before the current default layout existed (Settings::layoutVersion) is replaced once.
    const bool keepSaved =
        m_settings.layoutVersion >= Settings::kLayoutVersion && hasSavedLayout(dockspace, names);
    if (keepSaved || buildDefaultDockLayout(dockspace, workSize, names, &openNames)) {
      m_layoutChecked = true;  // else: zero-sized viewport (minimised window), try again next frame
      if (m_settings.layoutVersion != Settings::kLayoutVersion) {
        m_settings.layoutVersion = Settings::kLayoutVersion;
        if (m_options.persist) saveSettings();
      }
    }
  }
  if (m_layoutResetRequested && buildDefaultDockLayout(dockspace, workSize, names, &openNames)) {
    m_layoutResetRequested = false;
    m_layoutChecked = true;
  }
}

void App::resetLayout() {
  m_layoutResetRequested = true;
  requestRedraw();
}

void App::drawMenuBar() {
  if (!ImGui::BeginMainMenuBar()) return;
  if (ImGui::BeginMenu("File")) {
    if (ImGui::MenuItem("Open...", "Ctrl+O")) m_commands.run("file.open");
    if (ImGui::BeginMenu("Open Recent", !m_settings.recentFiles.empty())) {
      const std::vector<std::string> recent = m_settings.recentFiles;  // openFile may reorder the list later
      for (const std::string& r : recent) {
        if (ImGui::MenuItem(r.c_str())) openFile(pathFromUtf8(r));
      }
      ImGui::EndMenu();
    }
    if (!m_sampleTrace.empty() && ImGui::MenuItem("Open Sample Trace")) m_commands.run("file.openSample");
    if (ImGui::MenuItem("Close", nullptr, false, m_document != nullptr)) closeDocument();
    ImGui::Separator();
    if (ImGui::MenuItem("Quit", "Ctrl+Q")) requestQuit();
    ImGui::EndMenu();
  }
  m_capture->drawMenu();
  if (ImGui::BeginMenu("View")) {
    for (PanelEntry& e : m_panels.entries()) ImGui::MenuItem(e.panel->name(), nullptr, &e.open);
    ImGui::Separator();
    if (ImGui::MenuItem("Reset layout")) m_commands.run("view.layout.reset");
    ImGui::Separator();
    {
      // WP-54: analysis options that every panel follows (through the SelectionBus).
      const bool hasScopes = m_document && !m_document->model().scopeEvents.empty();
      const bool hasFibers = m_document && !m_document->model().fiberSwitches.empty();
      bool blend = m_selection.state().viewOptions.blendScopes;
      if (ImGui::MenuItem("Blend instrumentation scopes into sampled stacks", nullptr, &blend, hasScopes)) {
        m_selection.setBlendScopes(blend);  // the subscription below keeps the setting (and saves it)
      }
      bool group = m_selection.state().viewOptions.groupByFiber;
      if (ImGui::MenuItem("Group by fiber", nullptr, &group, hasFibers)) m_selection.setGroupByFiber(group);
    }
    ImGui::Separator();
    if (ImGui::BeginMenu("Theme")) {
      if (ImGui::RadioButton("System (follow the OS)", m_settings.theme == ThemeKind::System))
        setTheme(ThemeKind::System);
      if (ImGui::RadioButton("Light", m_settings.theme == ThemeKind::Light)) setTheme(ThemeKind::Light);
      if (ImGui::RadioButton("Dark", m_settings.theme == ThemeKind::Dark)) setTheme(ThemeKind::Dark);
      ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Memory limit")) {
      // WP-64: above the limit the viewer frees timeline detail levels and stops caching analysis results.
      const uint64_t physical = physicalMemoryBytes();
      struct Choice {
        uint32_t percent;
        const char* name;
      };
      for (const Choice c : {Choice{50, "50%"}, Choice{60, "60%"}, Choice{75, "75% (default)"},
                             Choice{90, "90%"}, Choice{0, "No limit"}}) {
        std::string label = c.name;
        if (c.percent != 0 && physical != 0)
          label += "  (" + formatBytes(memoryCeilingBytes(c.percent, physical)) + ")";
        if (ImGui::MenuItem(label.c_str(), nullptr, m_settings.memoryCeilingPercent == c.percent))
          setMemoryCeilingPercent(c.percent);
      }
      ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("UI Scale")) {
      for (const float s : {0.75f, 1.0f, 1.25f, 1.5f, 2.0f}) {
        const std::string label = std::to_string(static_cast<int>(std::lround(s * 100.0f))) + "%";
        if (ImGui::MenuItem(label.c_str(), nullptr, std::fabs(m_settings.uiScale - s) < 0.01f))
          setUserScale(s);
      }
      ImGui::EndMenu();
    }
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu("Help")) {
    if (!m_userGuide.empty() && ImGui::MenuItem("User Guide", "F1")) openUserGuide();
    if (ImGui::MenuItem("Command Palette...", "Ctrl+P")) m_paletteRequested = true;
    if (ImGui::MenuItem("Keyboard Shortcuts...", "?")) m_shortcutSheet.open();
    ImGui::Separator();
    if (ImGui::MenuItem("About Hotvane...")) m_aboutDialog.open();
    ImGui::EndMenu();
  }
  ImGui::EndMainMenuBar();
}

// WP-67e: the session tab strip below the toolbar position: one tab per open session (this app has one
// document, so one tab: the trace file name with a close button; closing it closes the document).
void App::drawSessionTabs() {
  const ThemePalette& p = *m_palette;
  const float em = ImGui::GetFontSize();
  const float height = em + ImGui::GetStyle().FramePadding.y * 2.0f + 2.0f;
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(6.0f, 0.0f));
  ImGui::PushStyleColor(ImGuiCol_WindowBg, ImGui::ColorConvertU32ToFloat4(p.chromeBg));
  const ImGuiWindowFlags flags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings;
  if (ImGui::BeginViewportSideBar("##SessionTabs", ImGui::GetMainViewport(), ImGuiDir_Up, height, flags)) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 origin = ImGui::GetWindowPos();
    const ImVec2 size = ImGui::GetWindowSize();
    dl->AddLine(ImVec2(origin.x, origin.y + size.y - 1.0f),
                ImVec2(origin.x + size.x, origin.y + size.y - 1.0f), p.border);
    if (m_document) {
      const std::string name = m_document->path().empty() ? std::string("Live capture")
                                                          : pathToUtf8(m_document->path().filename());
      const float pad = em * 0.6f;
      const float closeSize = em * 0.9f;
      const float width = ImGui::CalcTextSize(name.c_str()).x + pad * 3.0f + closeSize;
      const ImVec2 a(origin.x + 6.0f, origin.y + 2.0f), b(a.x + width, origin.y + size.y);
      dl->AddRectFilled(a, b, p.windowBg, 3.0f, ImDrawFlags_RoundCornersTop);
      dl->AddRect(a, b, p.border, 3.0f, ImDrawFlags_RoundCornersTop);
      dl->AddLine(ImVec2(a.x + 1.0f, a.y), ImVec2(b.x - 1.0f, a.y), p.accent, 2.0f);
      dl->AddRectFilled(ImVec2(a.x + 1.0f, b.y - 1.0f), ImVec2(b.x - 1.0f, b.y), p.windowBg);
      dl->AddText(ImVec2(a.x + pad, a.y + (b.y - a.y - em) * 0.5f), p.text, name.c_str());
      ImGui::SetCursorScreenPos(ImVec2(b.x - pad - closeSize, a.y + (b.y - a.y - closeSize) * 0.5f));
      const bool close = ImGui::InvisibleButton("##closesession", ImVec2(closeSize, closeSize));
      const ImVec2 cmin = ImGui::GetItemRectMin(), cmax = ImGui::GetItemRectMax();
      if (ImGui::IsItemHovered()) {
        dl->AddRectFilled(cmin, cmax, p.hover, 2.0f);
        ImGui::SetTooltip("Close the trace");
      }
      const float m = closeSize * 0.3f;
      dl->AddLine(ImVec2(cmin.x + m, cmin.y + m), ImVec2(cmax.x - m, cmax.y - m), p.textMuted, 1.5f);
      dl->AddLine(ImVec2(cmin.x + m, cmax.y - m), ImVec2(cmax.x - m, cmin.y + m), p.textMuted, 1.5f);
      if (close) closeDocument();
    } else {
      ImGui::SetCursorPos(ImVec2(8.0f, (height - em) * 0.5f));
      ImGui::TextDisabled("No trace open. File > Open (Ctrl+O), drop a .hotvane file here, or record one:");
      ImGui::SameLine();
      if (ImGui::SmallButton("Run a program...")) m_capture->openDialog(capture::CaptureMode::Launch);
      if (!m_sampleTrace.empty()) {
        ImGui::SameLine();
        if (ImGui::SmallButton("Open the sample trace")) m_commands.run("file.openSample");
      }
    }
  }
  ImGui::End();
  ImGui::PopStyleColor();
  ImGui::PopStyleVar();
}

void App::openUserGuide() {
  if (!m_renderer->openExternally(pathToUtf8(m_userGuide)))
    toast(ToastLevel::Error, "Cannot open the user guide: " + pathToUtf8(m_userGuide));
}

void App::demoSelect() {
  if (!m_options.demoSelect || !m_document || m_demoSelections >= 12) return;
  for (const PanelEntry& e : m_panels.entries()) {
    const auto* graph = dynamic_cast<const CallGraphPanel*>(e.panel.get());
    if (graph == nullptr || !graph->tree() || graph->tree()->children.empty()) continue;
    if (graph->tree().get() == m_demoTree) continue;  // select once per tree the Call Graph delivers
    m_demoTree = graph->tree().get();
    const analysis::NodeAgg* node = graph->tree().get();
    for (int depth = 0; depth < 3 && !node->children.empty(); ++depth) node = &node->children.front();
    m_selection.setSelectedFunction(node->key);
    for (const PanelEntry& other : m_panels.entries()) {  // the statistics strip shows the same function
      if (auto* stats = dynamic_cast<FunctionStatsPanel*>(other.panel.get()))
        stats->populateFromSelection(panelContext());
    }
    ++m_demoSelections;
    requestRedraw();
  }
}

void App::drawStatusBar() {
  const ImGuiWindowFlags flags =
      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_MenuBar;
  if (ImGui::BeginViewportSideBar("##StatusBar", ImGui::GetMainViewport(), ImGuiDir_Down,
                                  ImGui::GetFrameHeight(), flags)) {
    if (ImGui::BeginMenuBar()) {
      m_statusBar.update(m_document.get(), m_documentGeneration);
      m_statusBar.draw(m_document.get(), m_selection.state(), m_lastError);
      if (m_statusBar.symbolsClicked()) m_selection.requestPanel(SymbolsPanel::kName);
      m_capture->drawStatusSegment();
      if (m_livePhase != LivePhase::None) {
        const LiveUiState live = liveUiState();
        m_liveStatusLine = liveStatusText(live);
        ImGui::SameLine();
        ImGui::TextDisabled("|");
        ImGui::SameLine();
        const ImVec4 red = ImGui::ColorConvertU32ToFloat4(m_palette->error),
                     amber = ImGui::ColorConvertU32ToFloat4(m_palette->warn);
        const bool hot = (live.phase == LiveUiState::Phase::Running && !live.paused) ||
                         live.phase == LiveUiState::Phase::Failed;
        ImGui::TextColored(hot ? red : amber, "%s", m_liveStatusLine.c_str());
        if (ImGui::IsItemClicked()) {
          if (PanelEntry* p = m_panels.find(kLivePanelName)) p->open = true;
        }
      } else {
        m_liveStatusLine.clear();
      }
      const std::vector<JobQueue::Info> jobs = m_jobs.active();
      if (!jobs.empty()) {
        const JobQueue::Info& job = jobs.front();
        const float barWidth = ImGui::GetFontSize() * 10.0f;
        const float width = ImGui::CalcTextSize(job.label.c_str()).x + barWidth + ImGui::GetFontSize() * 6.0f;
        ImGui::SameLine(std::max(ImGui::GetCursorPosX(), ImGui::GetWindowWidth() - width));
        drawSpinner(ImGui::GetFontSize() * 0.4f, 2.0f, ImGui::GetColorU32(ImGuiCol_PlotHistogram));
        ImGui::SameLine();
        ImGui::TextUnformatted(job.label.c_str());
        ImGui::SameLine();
        ImGui::ProgressBar(job.progress, ImVec2(barWidth, 0.0f));
        ImGui::SameLine();
        ImGui::PushID(static_cast<int>(job.id));
        if (ImGui::SmallButton("Cancel")) m_jobs.cancel(job.id);
        ImGui::PopID();
      }
      ImGui::EndMenuBar();
    }
  }
  ImGui::End();
}

void App::drawCommandPalette() {
  if (m_paletteRequested) {
    m_paletteRequested = false;
    // Panel toggles are registered lazily so panels added after init() show up.
    for (PanelEntry& e : m_panels.entries()) {
      const std::string name = e.panel->name();
      m_commands.add({"view.panel." + name, "View: Toggle " + name + " Panel", "", [this, name] {
                        if (PanelEntry* p = m_panels.find(name)) p->open = !p->open;
                      }});
    }
    m_paletteOpen = true;
    m_paletteQuery = {};
    m_paletteSelected = 0;
    ImGui::OpenPopup("##CommandPalette");
  }
  if (!m_paletteOpen) return;

  const ImGuiViewport* vp = ImGui::GetMainViewport();
  ImGui::SetNextWindowPos(ImVec2(vp->GetCenter().x, vp->Pos.y + vp->Size.y * 0.2f), ImGuiCond_Always,
                          ImVec2(0.5f, 0.0f));
  ImGui::SetNextWindowSize(ImVec2(ImGui::GetFontSize() * 34.0f, 0.0f));
  if (!ImGui::BeginPopup("##CommandPalette", ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove |
                                                 ImGuiWindowFlags_NoSavedSettings |
                                                 ImGuiWindowFlags_AlwaysAutoResize)) {
    m_paletteOpen = false;
    return;
  }
  if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
  ImGui::SetNextItemWidth(-FLT_MIN);
  const bool edited =
      ImGui::InputTextWithHint("##query", "Type a command...", m_paletteQuery.data(), m_paletteQuery.size());
  const std::vector<const Command*> matches = m_commands.match(m_paletteQuery.data());
  if (edited) m_paletteSelected = 0;
  const int count = static_cast<int>(matches.size());
  if (ImGui::IsKeyPressed(ImGuiKey_DownArrow)) m_paletteSelected = std::min(m_paletteSelected + 1, count - 1);
  if (ImGui::IsKeyPressed(ImGuiKey_UpArrow)) m_paletteSelected = std::max(m_paletteSelected - 1, 0);
  m_paletteSelected = std::clamp(m_paletteSelected, 0, std::max(count - 1, 0));

  const Command* toRun = nullptr;
  for (int i = 0; i < count; ++i) {
    const Command& c = *matches[static_cast<size_t>(i)];
    if (ImGui::Selectable(c.title.c_str(), i == m_paletteSelected)) toRun = &c;
    if (!c.shortcut.empty()) {
      ImGui::SameLine(ImGui::GetWindowWidth() - ImGui::CalcTextSize(c.shortcut.c_str()).x -
                      ImGui::GetStyle().WindowPadding.x);
      ImGui::TextDisabled("%s", c.shortcut.c_str());
    }
  }
  if (count == 0) ImGui::TextDisabled("No matching commands");
  if ((ImGui::IsKeyPressed(ImGuiKey_Enter) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter)) && count > 0) {
    toRun = matches[static_cast<size_t>(m_paletteSelected)];
  }
  if (ImGui::IsKeyPressed(ImGuiKey_Escape)) {
    ImGui::CloseCurrentPopup();
    m_paletteOpen = false;
  }
  if (toRun) {
    const std::string id = toRun->id;
    ImGui::CloseCurrentPopup();
    m_paletteOpen = false;
    ImGui::EndPopup();
    m_commands.run(id);  // after the popup closes: the action may open another popup
    return;
  }
  ImGui::EndPopup();
}

}  // namespace hotvane::viewer
