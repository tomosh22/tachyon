#include "viewer/timeline/timeline_widget.h"

#include "viewer/memory_governor.h"

#include "analysis/thread_states.h"
#include "analysis/wait_reasons.h"
#include "viewer/common/rect_batch.h"
#include "viewer/common/scope_view_options.h"
#include "viewer/document.h"

#include <imgui_internal.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <map>

namespace hotvane::viewer::timeline {

namespace {

constexpr size_t kNoRow = std::numeric_limits<size_t>::max();
constexpr uint32_t kDefaultFlameDepths = 8;
constexpr float kBaseUi = 13.0f;  // font size the base geometry numbers were chosen for

const TimeLimits kEmptyLimits{};

ImU32 toIm(Color32 c) {
  return static_cast<ImU32>(c);
}

using common::RectBatch;

// False for a filter over the whole trace (one that only restricts threads or a subtree).
bool restrictsTime(const ViewFilter& filter, const TimeLimits& limits) {
  return filter.t0 > limits.traceStart || filter.t1 < limits.traceEnd;
}

}  // namespace

// ---------------------------------------------------------------------------------------------------------
// Per-document state. Replaced wholesale when the document (generation) changes.

struct TimelineWidget::RowCache {
  bool valid = false;
  bool pending = false;
  uint64_t t0 = 0, t1 = 0;
  uint32_t columns = 0;
  uint32_t depths = 0;  // flame depths queried (0 = none)
  analysis::StateBandResult band;
  analysis::SampleStripResult strip;
  analysis::TimelineResult flame;
};

struct TimelineWidget::DocState {
  std::shared_ptr<LodShared> shared;
  const model::TraceModel* model = nullptr;  // owned by `shared`
  JobQueue* jobs = nullptr;
  JobQueue::JobId job = 0;
  bool buildStarted = false;
  bool live = false;              // WP-65b: the document is a snapshot of a live capture
  uint64_t symbolGeneration = 0;  // PanelContext::symbolGeneration the caches were built for

  TimeLimits limits;
  TimeView view;
  double clockHz = 1e9;
  uint32_t platform = 0;

  std::vector<FrameTick> frameTicks;
  std::vector<RowFlags> flags;
  std::vector<ThreadIdx> order;
  bool orderDirty = true;
  bool orderUsedSummaries = false;
  std::vector<uint32_t> flameDepth;  // by thread, 0 = unknown yet
  std::vector<RowLayout> layout;
  std::vector<RowCache> rows;  // by thread

  // Overview strip contents: average fraction of Running over the ready threads.
  std::vector<float> overview;
  uint32_t overviewColumns = 0;
  size_t overviewReady = std::numeric_limits<size_t>::max();

  float rowsScrollY = 0;
  float rowsViewHeight = 0;
  float contentHeight = 0;

  // WP-54.
  ScopeLanesView scopes;
  FrameGraphView frames;
  PlotLanesView plots;
  bool hasScopes = false, hasFibers = false, hasFrameMarks = false;
  float threadsHeight = 0;  // content height of the thread rows (the markers / plot section starts here)

  ~DocState() { plots.reset(); }
};

struct TimelineWidget::Hit {
  bool inPlot = false;
  bool inGutter = false;
  size_t layoutIndex = kNoRow;
  ThreadIdx thread;
  RowSection section = RowSection::None;
  uint32_t depth = 0;
  uint64_t ts = 0;
  CallstackIdx stack;                                 // representative callstack node under the cursor
  FramePosition stackPosition = FramePosition::Leaf;  // strip stacks are leaves, flame spans are prefixes
  const analysis::TimelineSpan* span = nullptr;
  bool pending = false;
  float share = 0;
  // WP-54.
  uint32_t scopeLine = 0;
  std::optional<ScopeHit> scope;
  bool inSection = false;  // below the thread rows: the markers / plot section
  float sectionY = 0;      // y relative to the section top
};

TimelineWidget::TimelineWidget() = default;
TimelineWidget::~TimelineWidget() = default;

// ---------------------------------------------------------------------------------------------------------
// State access

const TimeLimits& TimelineWidget::limits() const {
  return m_doc ? m_doc->limits : kEmptyLimits;
}

TimeView TimelineWidget::view() const {
  return m_doc ? m_doc->view : TimeView{};
}

void TimelineWidget::setView(TimeView view) {
  if (!m_doc) return;
  m_doc->view = clampView(view, m_doc->limits);
  if (m_doc->live) m_follow = false;
}

bool TimelineWidget::isLive() const {
  return m_doc && m_doc->live;
}

void TimelineWidget::setFollow(bool follow) {
  m_follow = follow;
  if (follow && m_doc && m_doc->live) m_doc->view = fitView(m_doc->limits);
}

void TimelineWidget::fit() {
  if (m_doc) m_doc->view = fitView(m_doc->limits);
}

const std::vector<ThreadIdx>& TimelineWidget::rowOrder() const {
  static const std::vector<ThreadIdx> kEmpty;
  return m_doc ? m_doc->order : kEmpty;
}

RowFlags TimelineWidget::flagsOf(ThreadIdx thread) const {
  if (!m_doc || thread.get() >= m_doc->flags.size()) return {};
  return m_doc->flags[thread.get()];
}

void TimelineWidget::setExpanded(ThreadIdx thread, bool expanded) {
  if (m_doc && thread.get() < m_doc->flags.size()) m_doc->flags[thread.get()].expanded = expanded;
}

void TimelineWidget::setPinned(ThreadIdx thread, bool pinned) {
  if (m_doc && thread.get() < m_doc->flags.size()) {
    m_doc->flags[thread.get()].pinned = pinned;
    m_doc->orderDirty = true;
  }
}

void TimelineWidget::setHidden(ThreadIdx thread, bool hidden) {
  if (m_doc && thread.get() < m_doc->flags.size()) {
    m_doc->flags[thread.get()].hidden = hidden;
    m_doc->orderDirty = true;
  }
}

size_t TimelineWidget::lodBytes() const {
  const analysis::TimelineLod* lod = m_doc && m_doc->shared ? m_doc->shared->lodIfPrepared() : nullptr;
  return lod ? lod->memoryBytes() : 0;
}

size_t TimelineWidget::trimLod(size_t bytes) {
  if (!m_doc || !m_doc->shared || !m_doc->shared->lodOwner) return 0;
  if (m_doc->shared->lodIfPrepared() == nullptr) return 0;
  const size_t freed = m_doc->shared->lodOwner->trimMemory(bytes);
  if (freed > 0) {
    for (RowCache& r : m_doc->rows) r.valid = false;  // the zooms of the dropped levels are answered anew
  }
  return freed;
}

analysis::LodTrim TimelineWidget::lodTrim() const {
  const analysis::TimelineLod* lod = m_doc && m_doc->shared ? m_doc->shared->lodIfPrepared() : nullptr;
  return lod ? lod->trimState() : analysis::LodTrim{};
}

uint32_t TimelineWidget::lodDegradedBaseLevels() const {
  const analysis::TimelineLod* lod = m_doc && m_doc->shared ? m_doc->shared->lodIfPrepared() : nullptr;
  return lod ? lod->degradedBaseLevels() : 0;
}

bool TimelineWidget::lodFinished() const {
  if (!m_doc || !m_doc->shared) return false;
  const analysis::TimelineLod* lod = m_doc->shared->lodIfPrepared();
  if (m_doc->shared->failed.load(std::memory_order_acquire)) return true;
  return lod && lod->readyThreadCount() == lod->threadCount();
}

size_t TimelineWidget::lodReadyThreads() const {
  if (!m_doc || !m_doc->shared) return 0;
  const analysis::TimelineLod* lod = m_doc->shared->lodIfPrepared();
  return lod ? lod->readyThreadCount() : 0;
}

const std::string& TimelineWidget::lodError() const {
  static const std::string kNone;
  return m_doc && m_doc->shared ? m_doc->shared->error : kNone;
}

bool TimelineWidget::applySelectionAsFilter(SelectionBus& bus) {
  if (!m_selection) return false;
  ViewFilter filter;
  if (bus.state().timeFilter) filter = *bus.state().timeFilter;  // keep thread / function restrictions
  filter.t0 = m_selection->t0;
  filter.t1 = m_selection->t1;
  bus.setTimeFilter(filter);
  m_appliedRange = *m_selection;
  return true;
}

void TimelineWidget::clearSelection(SelectionBus* bus) {
  m_selection.reset();
  if (bus) bus->setSelectedWait(std::nullopt);  // WP-46: the persistent wake-up arrow goes too
  const std::optional<TickRange> applied = m_appliedRange;
  m_appliedRange.reset();
  if (!bus || !bus->state().timeFilter) return;
  const ViewFilter& current = *bus->state().timeFilter;
  // Only the time range this widget applied is ours to remove; a filter another panel set (or changed since)
  // stays as it is.
  if (!applied || current.t0 != applied->t0 || current.t1 != applied->t1) return;
  if (!current.threads && !current.subtreeRoot && !current.subtreePath && !current.function) {
    bus->setTimeFilter(std::nullopt);
    return;
  }
  // Restrictions from other panels survive: only the time range goes back to the whole trace.
  ViewFilter whole = current;
  whole.t0 = m_doc ? m_doc->limits.traceStart : 0;
  whole.t1 = m_doc ? m_doc->limits.traceEnd : 0;
  bus->setTimeFilter(whole);
}

void TimelineWidget::setThreadFilter(SelectionBus& bus, std::vector<ThreadIdx> threads) {
  if (!m_doc || !m_doc->model) return;
  const size_t count = m_doc->model->threads.size();
  std::erase_if(threads, [count](ThreadIdx t) { return !t.valid() || t.get() >= count; });
  std::sort(threads.begin(), threads.end());
  threads.erase(std::unique(threads.begin(), threads.end()), threads.end());

  const std::optional<ViewFilter>& current = bus.state().timeFilter;
  if (threads.empty()) {
    if (!current || !current->threads) return;
    ViewFilter filter = *current;
    filter.threads.reset();
    if (!restrictsTime(filter, m_doc->limits) && !filter.subtreeRoot && !filter.subtreePath &&
        !filter.function)
      bus.setTimeFilter(std::nullopt);
    else
      bus.setTimeFilter(filter);
    return;
  }
  ViewFilter filter;
  if (current) {
    filter = *current;
  } else {
    filter.t0 = m_doc->limits.traceStart;
    filter.t1 = m_doc->limits.traceEnd + 1;  // half-open: keeps a sample at the very end
  }
  filter.threads = std::move(threads);
  bus.setTimeFilter(filter);
}

// ---------------------------------------------------------------------------------------------------------
// Document lifecycle

void TimelineWidget::onDocumentChanged(const Document* document) {
  // Also when the panel is hidden and never drawn again: drop the old model, LOD and build job right away.
  if (!document || document != m_documentPtr) {
    m_carry.reset();
    if (document && m_doc && m_streamId != 0 && document->streamId() == m_streamId) {
      Carry carry;
      carry.view = m_doc->view;
      carry.traceStart = m_doc->limits.traceStart;
      if (m_doc->live) carry.selection = m_selection;
      carry.wasFit = m_doc->view == fitView(m_doc->limits);
      carry.flags = m_doc->flags;
      for (const model::Thread& t : m_doc->model->threads) carry.threadIds.emplace_back(t.pid, t.tid);
      carry.rowsScrollY = m_doc->rowsScrollY;
      m_carry = std::move(carry);
    }
    resetDocument();
  }
}

void TimelineWidget::resetDocument() {
  if (m_doc && m_doc->jobs && m_doc->job != 0) m_doc->jobs->cancel(m_doc->job);
  m_doc.reset();
  m_documentPtr = nullptr;
  m_selection.reset();
  m_selectedNode = CallstackIdx();  // node indices belong to the old model
  m_selectedPosition = FramePosition::Leaf;
  m_publishedFunction.reset();
  m_drag = {};
  m_hoverPublished = false;
  m_pendingNav.reset();
  m_scrollToThread = ThreadIdx();
  m_arrows.clear();
  m_highlightIndex.reset();
  m_highlightGeneration = 0;
  m_highlightRects.clear();
}

void TimelineWidget::startDocument(const PanelContext& context) {
  resetDocument();
  m_generation = context.documentGeneration;
  m_documentPtr = context.document;
  m_streamId = context.document->streamId();
  auto doc = std::make_unique<DocState>();
  doc->live = context.document->isLive();
  // WP-65b: a live snapshot arrives with its timeline index already built (off the UI thread), so the swap
  // never shows rows without one.
  const std::shared_ptr<LodShared>& prebuilt = context.document->prebuiltLod();
  if (prebuilt && prebuilt->model == context.document->sharedModel()) {
    doc->shared = prebuilt;
    doc->buildStarted = true;
  } else {
    doc->shared = std::make_shared<LodShared>(context.document->sharedModel());
  }
  const model::TraceModel& model = *doc->shared->model;
  doc->model = &model;
  doc->limits.traceStart = model.header.start_ts;
  doc->limits.traceEnd = std::max(model.header.end_ts, model.header.start_ts + 1);
  doc->limits.minSpan = 16.0;
  doc->view = fitView(doc->limits);
  doc->clockHz = model.header.clock_frequency_hz ? static_cast<double>(model.header.clock_frequency_hz) : 1e9;
  doc->platform = model.header.platform;
  doc->frameTicks = buildFrameTicks(model);
  doc->flags.assign(model.threads.size(), RowFlags{});
  if (m_carry) {  // the preview of this stream was replaced: keep the user's place
    if (doc->live) {
      // The window moves on with every snapshot: a view the user placed keeps its absolute position (and
      // slides out at the left edge); Follow shows the whole newest window.
      if (!m_follow) {
        TimeView v = m_carry->view;
        v.start += static_cast<double>(m_carry->traceStart) - static_cast<double>(doc->limits.traceStart);
        doc->view = clampView(v, doc->limits);
      }
      m_selection = m_carry->selection;
    } else if (!m_carry->wasFit) {
      doc->view = clampView(m_carry->view, doc->limits);
    }
    // WP-67: the complete model may number the threads differently (a thread without a ThreadRec that only
    // later chunks mention): the row flags follow the (pid, tid) of their thread.
    bool sameThreads =
        m_carry->flags.size() == model.threads.size() && m_carry->threadIds.size() == model.threads.size();
    for (size_t i = 0; sameThreads && i < model.threads.size(); ++i)
      sameThreads = m_carry->threadIds[i] == std::make_pair(model.threads[i].pid, model.threads[i].tid);
    if (sameThreads) {
      doc->flags = m_carry->flags;
    } else if (m_carry->threadIds.size() == m_carry->flags.size()) {
      std::map<std::pair<uint32_t, uint32_t>, size_t> old;
      for (size_t i = 0; i < m_carry->threadIds.size(); ++i) old.emplace(m_carry->threadIds[i], i);
      for (size_t i = 0; i < model.threads.size(); ++i) {
        const auto it = old.find({model.threads[i].pid, model.threads[i].tid});
        if (it != old.end()) doc->flags[i] = m_carry->flags[it->second];
      }
    }
    doc->rowsScrollY = m_carry->rowsScrollY;
    m_pendingScrollY = m_carry->rowsScrollY;
    m_carry.reset();
  }
  doc->flameDepth.assign(model.threads.size(), 0);
  doc->rows.resize(model.threads.size());
  doc->hasScopes = common::traceHasScopes(model);
  doc->hasFibers = common::traceHasFibers(model);
  doc->hasFrameMarks = !model.frameMarks.empty();
  doc->frames.reset(context.settings ? context.settings->frameBudgetMs : kDefaultFrameBudgetMs);
  doc->plots.start(context, doc->shared->model, m_options.buildInline);

  m_doc = std::move(doc);
  m_hoveredScope.reset();
}

void TimelineWidget::startBuild(const PanelContext& context) {
  DocState& d = *m_doc;
  d.buildStarted = true;
  analysis::LodOptions options;
  // WP-64: what the memory ceiling leaves for the index after the model (at least a few levels' worth).
  const uint64_t ceiling =
      m_options.memoryCeilingBytes != 0
          ? m_options.memoryCeilingBytes
          : (context.memoryCeilingBytes != 0
                 ? context.memoryCeilingBytes
                 : memoryCeilingBytes(context.settings ? context.settings->memoryCeilingPercent : 0,
                                      physicalMemoryBytes()));
  if (ceiling != 0) {
    const uint64_t model = d.model->residentBytes();
    options.maxBytes = std::max<uint64_t>(ceiling > model ? ceiling - model : 0, uint64_t{32} << 20);
  }
  if (m_options.buildInline || !context.jobs) {
    buildLodShared(*d.shared, options, nullptr, {});
    d.shared->finished.store(true, std::memory_order_release);
  } else {
    d.jobs = context.jobs;
    const PanelContext redraw = context;  // only the redraw hook is used from the completion
    d.job = startLodBuild(*context.jobs, d.shared, options, [redraw] { redraw.requestRedraw(); });
  }
}

void TimelineWidget::onSelectionChanged(const PanelContext& context, const SelectionState& state,
                                        SelectionField field) {
  if (field == SelectionField::All) {
    m_selection.reset();  // a new document or an explicit reset
    m_pendingNav.reset();
  }
  if (field == SelectionField::Navigation && state.navigation.serial != 0 &&
      state.navigation.serial != m_lastNavSerial) {
    m_lastNavSerial = state.navigation.serial;
    m_pendingNav = state.navigation;
  }
  if ((field == SelectionField::SelectedFunction || field == SelectionField::All) &&
      state.selectedFunction != m_publishedFunction) {
    // Someone else changed the function selection: the clicked frame is no longer ours to keep re-keying.
    m_selectedNode = CallstackIdx();
    m_publishedFunction.reset();
  }
  if (field != SelectionField::Hovered) context.requestRedraw();
}

void TimelineWidget::applyNavigation() {
  if (!m_pendingNav || !m_doc) return;
  DocState& d = *m_doc;
  const NavigationRequest nav = *m_pendingNav;
  m_pendingNav.reset();
  if (nav.thread.valid() && nav.thread.get() < d.flags.size() && d.flags[nav.thread.get()].hidden) {
    d.flags[nav.thread.get()].hidden = false;  // a hidden row cannot be navigated to
    d.orderDirty = true;
  }
  if (nav.t1 > nav.t0) d.view = viewFromRange(d.limits, {nav.t0, nav.t1}, 0.1);
  m_scrollToThread = nav.thread;
}

std::optional<float> TimelineWidget::bandCenterY(ThreadIdx thread) const {
  if (!m_doc) return std::nullopt;
  for (const RowLayout& r : m_doc->layout) {
    if (r.thread == thread) {
      return m_geometry.rowsContentY0 + r.y0 + bandTop(m_rowGeometry) + m_rowGeometry.bandHeight * 0.5f;
    }
  }
  return std::nullopt;
}

// ---------------------------------------------------------------------------------------------------------
// Per-frame preparation

void TimelineWidget::updateOrder() {
  DocState& d = *m_doc;
  const auto* summaries = d.shared->summariesIfReady();
  // Only the Running-time order depends on the summaries. Until they are ready it is the trace order (all
  // keys tie), so the rows do not jump around while other sort keys are unaffected by the build finishing.
  if (summaries && !d.orderUsedSummaries && m_options.sortKey == SortKey::RunningTime) d.orderDirty = true;
  if (!d.orderDirty) return;
  d.orderDirty = false;
  d.orderUsedSummaries = summaries != nullptr || m_options.sortKey != SortKey::RunningTime;

  const model::TraceModel& model = *d.model;
  std::vector<ThreadSortInfo> infos(model.threads.size());
  for (size_t t = 0; t < infos.size(); ++t) {
    ThreadSortInfo& i = infos[t];
    i.thread = ThreadIdx(static_cast<uint32_t>(t));
    i.name = model.threads[t].name;
    i.tid = model.threads[t].tid;
    i.sampleCount = t < model.samplesByThread.size() ? model.samplesByThread[t].ts.size() : 0;
    i.runningTicks = summaries && t < summaries->size() ? (*summaries)[t].runningTicks : 0;
  }
  d.order = orderRows(infos, d.flags, m_options.sortKey, m_options.reverseSort);
}

void TimelineWidget::updateFlameDepths() {
  DocState& d = *m_doc;
  const analysis::TimelineLod* lod = d.shared->lodIfPrepared();
  if (!lod || lod->levels().empty()) return;
  const size_t top = lod->levels().size() - 1;
  for (const ThreadIdx t : d.order) {
    if (d.flameDepth[t.get()] != 0 || !lod->threadReady(t)) continue;
    analysis::LodBucket bucket;
    uint32_t depth = kDefaultFlameDepths;
    if (lod->bucket(t, top, 0, bucket)) depth = std::max<uint32_t>(bucket.maxDepth, 1);
    d.flameDepth[t.get()] = std::min(depth, m_options.maxFlameDepths);
  }
}

uint32_t TimelineWidget::flameDepthFor(ThreadIdx thread) const {
  const uint32_t known = thread.get() < m_doc->flameDepth.size() ? m_doc->flameDepth[thread.get()] : 0;
  return known ? known : kDefaultFlameDepths;
}

void TimelineWidget::refreshRow(const PanelContext& context, const RowLayout& row, RowCache& cache) {
  (void)context;
  DocState& d = *m_doc;
  const analysis::TimelineLod* lod = d.shared->lodIfPrepared();
  const TickRange window = queryWindow(d.view, d.limits);
  const uint32_t columns = std::clamp<uint32_t>(
      static_cast<uint32_t>(m_geometry.plotWidth / static_cast<float>(std::max(m_options.columnPixels, 1u))),
      1u, analysis::kMaxPixelWidth);
  const uint32_t depths = row.expanded && modeHasSampled(row.mode) ? row.flameDepths : 0;

  const bool sameKey = cache.valid && cache.t0 == window.t0 && cache.t1 == window.t1 &&
                       cache.columns == columns && cache.depths == depths;
  if (sameKey) {
    // A pending result cannot change until the thread becomes ready.
    if (!cache.pending || !lod || !lod->threadReady(row.thread)) return;
  }
  cache.valid = true;
  cache.t0 = window.t0;
  cache.t1 = window.t1;
  cache.columns = columns;
  cache.depths = depths;
  if (!lod) {
    cache.pending = true;
    cache.band.columns.clear();
    cache.strip.columns.clear();
    cache.flame.spans.clear();
    return;
  }
  // One fused call for the band and the strip of the row (WP-64).
  analysis::RowQuery rq;
  rq.thread = row.thread;
  rq.t0 = window.t0;
  rq.t1 = window.t1;
  rq.pixelWidth = columns;
  if (!lod->rowColumns(rq, cache.band, cache.strip).ok()) {
    cache.band.columns.clear();
    cache.strip.columns.clear();
  }
  ++m_stats.bandQueries;
  ++m_stats.stripQueries;
  cache.pending = cache.band.pending || cache.strip.pending;
  if (depths > 0) {
    analysis::TimelineQuery tq;
    tq.thread = row.thread;
    tq.depthBegin = 1;
    tq.depthEnd = 1 + depths;
    tq.t0 = window.t0;
    tq.t1 = window.t1;
    tq.pixelWidth = columns;
    if (!lod->timeline(tq, cache.flame).ok()) cache.flame.spans.clear();
    ++m_stats.flameQueries;
    cache.pending = cache.pending || cache.flame.pending;
  } else {
    cache.flame.spans.clear();
  }
}

// ---------------------------------------------------------------------------------------------------------
// Drawing

void TimelineWidget::draw(const PanelContext& context) {
  m_palette = &paletteOf(context);
  m_stats = {};
  m_tooltip.clear();
  if (!context.document) {
    if (m_doc) resetDocument();
    ImGui::TextDisabled("No trace open.");
    return;
  }
  if (!m_doc || context.documentGeneration != m_generation || context.document != m_documentPtr) {
    startDocument(context);
  }
  m_viewBaseline = m_doc->view;  // WP-65b: a change during this frame is the user's: Follow ends
  const float ui = std::max(0.5f, ImGui::GetFontSize() / kBaseUi);
  m_rowGeometry = RowGeometry{};
  m_rowGeometry.bandHeight *= ui;
  m_rowGeometry.stripHeight *= ui;
  m_rowGeometry.rowPadding *= ui;
  m_rowGeometry.flameDepthHeight *= ui;
  m_rowGeometry.flameGap *= ui;
  m_rowGeometry.rowSpacing *= ui;
  m_rowGeometry.scopeLineHeight *= ui;
  m_rowGeometry.scopeGap *= ui;
  m_globalGeometry = GlobalGeometry{};
  m_globalGeometry.markerLaneHeight *= ui;
  m_globalGeometry.plotHeaderHeight *= ui;
  m_globalGeometry.plotLaneHeight *= ui;
  m_globalGeometry.gap *= ui;
  m_globalGeometry.sectionGap *= ui;

  if (m_doc->symbolGeneration != context.symbolGeneration) {
    // Function keys (selection highlight, by-function colours, labels) change when modules resolve: drop the
    // row caches and refresh the key of the clicked frame.
    m_doc->symbolGeneration = context.symbolGeneration;
    for (RowCache& r : m_doc->rows) r.valid = false;
    // Only while the bus still holds the key this widget published for the click (nobody else changed it).
    if (m_selectedNode.valid() && context.selection && m_publishedFunction &&
        context.selection->state().selectedFunction == m_publishedFunction) {
      m_publishedFunction =
          functionKeyForNode(*m_doc->model, context.symbols, m_selectedNode, m_selectedPosition);
      context.selection->setSelectedFunction(m_publishedFunction);
    }
  }
  if (!m_doc->buildStarted && !m_options.deferLodBuild) startBuild(context);
  applyNavigation();
  updateOrder();
  updateFlameDepths();
  updateInstrumentation(context);
  m_anyHovered = false;
  m_doc->frames.setPalette(m_palette);
  m_doc->plots.setPalette(m_palette);
  m_doc->scopes.setPalette(m_palette);

  drawToolbar(context);
  drawStatusLine(context);

  const ImVec2 avail = ImGui::GetContentRegionAvail();
  const ImVec2 base = ImGui::GetCursorScreenPos();
  const float gutter = m_options.gutterWidth * ui;
  m_geometry.gutterX0 = base.x;
  m_geometry.plotX0 = base.x + gutter;
  m_geometry.plotWidth = std::max(40.0f, avail.x - gutter - ImGui::GetStyle().ScrollbarSize);

  drawOverview(context);
  drawHeader(context);
  drawFrameGraphStrip(context);
  drawRows(context);
  handleKeys(context);
  if (m_doc && m_doc->live && m_follow && m_doc->view != m_viewBaseline) m_follow = false;
}

// WP-67e: the navigation-mode toolbar above the thread labels: pointer / zoom / pan / measure and the sort
// menu, drawn as small vector glyphs (no icon font).
void TimelineWidget::drawNavToolbar(const PanelContext& context, float x0, float y0, float x1, float y1) {
  (void)context;
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const float em = ImGui::GetFontSize();
  const float size = std::min(y1 - y0 - 2.0f, em * 1.3f);
  if (size < 6.0f || x1 - x0 < size * 5.0f) return;
  const float top = y0 + (y1 - y0 - size) * 0.5f;
  const ImVec2 cursor = ImGui::GetCursorScreenPos();  // the layout continues below the header
  struct Button {
    const char* tip;
    NavMode mode;
    int glyph;
  };
  static constexpr Button kButtons[] = {
      {"Pointer: click selects, drag pans (Shift+drag selects a range)", NavMode::Pointer, 0},
      {"Zoom: drag a range to zoom into it", NavMode::Zoom, 1},
      {"Pan: drag moves the view", NavMode::Pan, 2},
      {"Measure: drag a range to measure it", NavMode::Measure, 3}};
  const ImU32 ink = m_palette->text;
  float x = x0 + 4.0f;
  int index = 0;
  for (int i = 0; i < 5; ++i, ++index, x += size + 2.0f) {
    const ImVec2 a(x, top), b(x + size, top + size);
    ImGui::SetCursorScreenPos(a);
    ImGui::PushID(index);
    const bool pressed = ImGui::InvisibleButton("##nav", ImVec2(size, size));
    ImGui::PopID();
    const bool hovered = ImGui::IsItemHovered();
    const bool active = i < 4 && m_navMode == kButtons[i].mode;
    if (active) dl->AddRectFilled(a, b, m_palette->accentSoft, 2.0f);
    if (active)
      dl->AddRect(a, b, m_palette->accent, 2.0f);
    else if (hovered)
      dl->AddRectFilled(a, b, m_palette->hover, 2.0f);
    const ImVec2 c((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f);
    const float r = size * 0.28f;
    const int glyph = i < 4 ? kButtons[i].glyph : 4;
    switch (glyph) {
      case 0:  // pointer arrow
        dl->AddTriangleFilled(ImVec2(c.x - r * 0.8f, c.y - r * 1.1f), ImVec2(c.x - r * 0.8f, c.y + r * 1.0f),
                              ImVec2(c.x + r * 0.9f, c.y + r * 0.2f), ink);
        break;
      case 1:  // magnifier
        dl->AddCircle(ImVec2(c.x - r * 0.2f, c.y - r * 0.2f), r * 0.9f, ink, 0, 1.4f);
        dl->AddLine(ImVec2(c.x + r * 0.45f, c.y + r * 0.45f), ImVec2(c.x + r * 1.2f, c.y + r * 1.2f), ink,
                    1.8f);
        break;
      case 2:  // double arrow
        dl->AddLine(ImVec2(c.x - r * 1.2f, c.y), ImVec2(c.x + r * 1.2f, c.y), ink, 1.4f);
        dl->AddTriangleFilled(ImVec2(c.x - r * 1.3f, c.y), ImVec2(c.x - r * 0.5f, c.y - r * 0.6f),
                              ImVec2(c.x - r * 0.5f, c.y + r * 0.6f), ink);
        dl->AddTriangleFilled(ImVec2(c.x + r * 1.3f, c.y), ImVec2(c.x + r * 0.5f, c.y - r * 0.6f),
                              ImVec2(c.x + r * 0.5f, c.y + r * 0.6f), ink);
        break;
      case 3:  // ruler
        dl->AddLine(ImVec2(c.x - r * 1.2f, c.y), ImVec2(c.x + r * 1.2f, c.y), ink, 1.4f);
        dl->AddLine(ImVec2(c.x - r * 1.2f, c.y - r * 0.7f), ImVec2(c.x - r * 1.2f, c.y + r * 0.7f), ink,
                    1.4f);
        dl->AddLine(ImVec2(c.x + r * 1.2f, c.y - r * 0.7f), ImVec2(c.x + r * 1.2f, c.y + r * 0.7f), ink,
                    1.4f);
        dl->AddLine(ImVec2(c.x, c.y - r * 0.4f), ImVec2(c.x, c.y + r * 0.4f), ink, 1.2f);
        break;
      default:  // sort: descending bars
        for (int k = 0; k < 3; ++k) {
          const float len = r * (2.4f - 0.8f * static_cast<float>(k));
          const float yy = c.y - r * 0.9f + r * 0.9f * static_cast<float>(k);
          dl->AddLine(ImVec2(c.x - r * 1.2f, yy), ImVec2(c.x - r * 1.2f + len, yy), ink, 1.6f);
        }
        break;
    }
    if (i < 4) {
      if (pressed) m_navMode = kButtons[i].mode;
      if (hovered) ImGui::SetTooltip("%s", kButtons[i].tip);
    } else {
      if (pressed) ImGui::OpenPopup("##navsort");
      if (hovered) ImGui::SetTooltip("Sort the threads");
    }
    if (i == 3) x += 4.0f;
  }
  ImGui::SetCursorScreenPos(cursor);
  if (ImGui::BeginPopup("##navsort")) {
    DocState& d = *m_doc;
    for (const SortKey k :
         {SortKey::RunningTime, SortKey::SampleCount, SortKey::Name, SortKey::ThreadId, SortKey::Natural}) {
      if (ImGui::MenuItem(sortKeyName(k), nullptr, k == m_options.sortKey)) {
        m_options.sortKey = k;
        d.orderDirty = true;
      }
    }
    ImGui::Separator();
    if (ImGui::MenuItem("Reverse", nullptr, m_options.reverseSort)) {
      m_options.reverseSort = !m_options.reverseSort;
      d.orderDirty = true;
    }
    ImGui::EndPopup();
  }
}

void TimelineWidget::drawToolbar(const PanelContext& context) {
  DocState& d = *m_doc;
  if (d.live) {  // WP-65b
    if (ImGui::Checkbox("Follow", &m_follow) && m_follow) {
      d.view = fitView(d.limits);
      m_viewBaseline = d.view;  // jumping to the newest window is not a user pan
    }
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Show the newest window and scroll with it. Panning or zooming turns it off.");
    ImGui::SameLine();
  }
  ImGui::SetNextItemWidth(ImGui::GetFontSize() * 9.0f);
  if (ImGui::BeginCombo("Sort", sortKeyName(m_options.sortKey))) {
    for (const SortKey k :
         {SortKey::RunningTime, SortKey::SampleCount, SortKey::Name, SortKey::ThreadId, SortKey::Natural}) {
      if (ImGui::Selectable(sortKeyName(k), k == m_options.sortKey)) {
        m_options.sortKey = k;
        d.orderDirty = true;
      }
    }
    ImGui::EndCombo();
  }
  ImGui::SameLine();
  if (ImGui::Checkbox("Reverse", &m_options.reverseSort)) d.orderDirty = true;
  ImGui::SameLine();
  ImGui::SetNextItemWidth(ImGui::GetFontSize() * 6.5f);
  const char* modeNames[] = {"Module", "Function"};
  int mode = static_cast<int>(m_options.colorMode);
  if (ImGui::Combo("Color by", &mode, modeNames, 2)) {
    m_options.colorMode = static_cast<FrameColorMode>(mode);
    for (RowCache& r : d.rows) r.valid = false;
  }
  ImGui::SameLine();
  if (ImGui::Button("Fit")) fit();
  ImGui::SameLine();
  if (ImGui::Button("Expand all")) {
    for (RowFlags& f : d.flags) f.expanded = true;
  }
  ImGui::SameLine();
  if (ImGui::Button("Collapse all")) {
    for (RowFlags& f : d.flags) f.expanded = false;
  }
  size_t hidden = 0;
  for (const RowFlags& f : d.flags) hidden += f.hidden ? 1 : 0;
  ImGui::SameLine();
  char label[48];
  std::snprintf(label, sizeof label, "Hidden (%zu)###hidden", hidden);
  if (ImGui::Button(label)) ImGui::OpenPopup("##hiddenthreads");
  if (ImGui::BeginPopup("##hiddenthreads")) {
    if (hidden == 0) ImGui::TextDisabled("No hidden threads");
    for (size_t t = 0; t < d.flags.size(); ++t) {
      if (!d.flags[t].hidden) continue;
      const std::string& name = d.model->threads[t].name;
      char item[160];
      std::snprintf(item, sizeof item, "Show %s (%u)##%zu", name.empty() ? "thread" : name.c_str(),
                    d.model->threads[t].tid, t);
      if (ImGui::MenuItem(item)) {
        d.flags[t].hidden = false;
        d.orderDirty = true;
      }
    }
    if (hidden > 1 && ImGui::MenuItem("Show all")) {
      for (RowFlags& f : d.flags) f.hidden = false;
      d.orderDirty = true;
    }
    ImGui::EndPopup();
  }
  ImGui::SameLine();
  ImGui::TextDisabled("(?)");
  if (ImGui::IsItemHovered()) {
    ImGui::SetTooltip(
        "Wheel: zoom at cursor   Shift+wheel: pan   Ctrl+wheel: scroll rows\n"
        "Drag: pan   Middle drag: pan   Shift+drag or drag on the ruler: select a range\n"
        "F: apply the selection as time filter   Esc: clear selection and filter\n"
        "Arrows / A D: pan   W S / + -: zoom   Home: fit   Z: zoom to selection\n"
        "Up/Down: previous/next thread   E: expand   P: pin   PgUp/PgDn: scroll\n"
        "Double-click a thread name or right-click for pin / hide / expand\n"
        "Right-click > Analyze only this thread: limit the analysis panels to it");
  }
  // WP-54: instrumentation controls, only for traces that have something to control.
  const bool anyFrames = d.hasFrameMarks;
  const bool anyPlots = d.plots.hasContent();
  if (d.hasScopes || d.hasFibers || anyFrames || anyPlots) {
    ImGui::BeginDisabled(!d.hasScopes);
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 6.0f);
    if (ImGui::BeginCombo("Rows", rowModeName(m_options.rowMode))) {
      for (const RowMode k : {RowMode::Sampled, RowMode::Scopes, RowMode::Both}) {
        if (ImGui::Selectable(rowModeName(k), k == m_options.rowMode)) setGlobalRowMode(k);
      }
      ImGui::EndCombo();
    }
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
      ImGui::SetTooltip(
          "What rows show: the sampled strip / flame chart, the instrumentation scope lanes, or both.\n"
          "Right-click a row to set it for that row only.");
    }
    SelectionBus* bus = context.selection;
    ImGui::SameLine();
    ImGui::BeginDisabled(!d.hasScopes || !bus);
    bool blend = bus ? bus->state().viewOptions.blendScopes : false;
    if (ImGui::Checkbox("Blend scopes", &blend) && bus) bus->setBlendScopes(blend);
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
      ImGui::SetTooltip("Blend instrumentation scopes into sampled stacks (Call Graph, Function List, ...).");
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(!d.hasFibers || !bus);
    bool group = bus ? bus->state().viewOptions.groupByFiber : false;
    if (ImGui::Checkbox("Group by fiber", &group) && bus) bus->setGroupByFiber(group);
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
      ImGui::SetTooltip(d.hasFibers ? "Pair and blend scopes per fiber, for every panel."
                                    : "The trace has no fiber events.");
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(!anyFrames);
    ImGui::Checkbox("Frame graph", &m_options.showFrameGraph);
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!anyPlots);
    ImGui::Checkbox("Plots / markers", &m_options.showPlots);
    ImGui::EndDisabled();
  }
}

void TimelineWidget::drawStatusLine(const PanelContext& context) {
  DocState& d = *m_doc;
  const analysis::TimelineLod* lod = d.shared->lodIfPrepared();
  if (d.shared->failed.load(std::memory_order_acquire)) {
    ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(m_palette->error), "Timeline index failed: %s",
                       d.shared->error.c_str());
  } else if (!lod || lod->readyThreadCount() < lod->threadCount()) {
    const size_t ready = lod ? lod->readyThreadCount() : 0;
    const size_t total = d.model->threads.size();
    ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(m_palette->warn),
                       "Building timeline index: %zu / %zu threads (%.0f%%)", ready, total,
                       lod ? static_cast<double>(lod->progress()) * 100.0 : 0.0);
    context.requestRedraw();
  } else {
    const TickRange window = queryWindow(d.view, d.limits);
    ImGui::Text("View %s  (%s)", formatDurationTicks(window.t1 - window.t0, d.clockHz).c_str(),
                formatTimeNs(d.view.start * 1e9 / d.clockHz, 1.0).c_str());
  }
  const SelectionState* sel = context.selection ? &context.selection->state() : nullptr;
  if (m_selection) {
    ImGui::SameLine();
    ImGui::Text("  Selection: %s  [F] apply  [Esc] clear",
                formatDurationTicks(m_selection->t1 - m_selection->t0, d.clockHz).c_str());
  }
  if (sel && sel->timeFilter && restrictsTime(*sel->timeFilter, d.limits)) {
    ImGui::SameLine();
    ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(m_palette->info), "  Filter: %s",
                       formatDurationTicks(sel->timeFilter->t1 - sel->timeFilter->t0, d.clockHz).c_str());
  }
  if (sel && sel->timeFilter && sel->timeFilter->threads) {
    const std::vector<ThreadIdx>& only = *sel->timeFilter->threads;
    std::string text = std::to_string(only.size()) + " threads";
    if (only.size() == 1 && only.front().valid() && only.front().get() < d.model->threads.size()) {
      const model::Thread& t = d.model->threads[only.front().get()];
      text = t.name.empty() ? "thread " + std::to_string(t.tid) : t.name;
    }
    ImGui::SameLine();
    ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(m_palette->info), "  Only: %s", text.c_str());
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("The analysis panels show only these threads. Right-click a thread to change it.");
    ImGui::SameLine();
    if (ImGui::SmallButton("x##clearthreads")) setThreadFilter(*context.selection, {});
  }
  // Frame rate of the whole viewer (the acceptance criterion is 60 fps), right aligned.
  char fps[64];
  const float framerate = ImGui::GetIO().Framerate;
  std::snprintf(fps, sizeof fps, "%.0f fps  %.1f ms", static_cast<double>(framerate),
                1000.0 / std::max(static_cast<double>(framerate), 1.0));
  const float fpsWidth = ImGui::CalcTextSize(fps).x;
  ImGui::SameLine(std::max(ImGui::GetCursorPosX(), ImGui::GetWindowContentRegionMax().x - fpsWidth));
  ImGui::TextDisabled("%s", fps);
}

// ---------------------------------------------------------------------------------------------------------
// Instance highlight (WP-47)

void TimelineWidget::drawInstanceHighlights(ImDrawList* dl, const PanelContext& context,
                                            const RowRange& visible, float originY) {
  m_highlightRects.clear();
  if (!m_doc || !context.selection) return;
  const InstanceHighlight& h = context.selection->state().instanceHighlight;
  if (!h.active()) {
    m_highlightIndex.reset();
    m_highlightGeneration = 0;
    return;
  }
  DocState& d = *m_doc;
  if (!m_highlightIndex || m_highlightGeneration != h.generation) {
    m_highlightIndex = std::make_unique<stats::InstanceIndex>(h.instances, d.model->threads.size());
    m_highlightGeneration = h.generation;
  }
  // Bounded work per frame: a cap on the rects of one frame (a row never produces more than its pixel width).
  constexpr size_t kMaxRectsPerFrame = 20000;
  size_t budget = kMaxRectsPerFrame;
  const ImU32 fill = rgbaWithAlpha(m_palette->highlight, 80), edge = m_palette->highlight;
  std::vector<stats::OverlayRect> rects;
  for (size_t i = visible.first; i < visible.last && budget > 0; ++i) {
    const RowLayout& row = d.layout[i];
    rects.clear();
    m_highlightIndex->rectsFor(row.thread, d.view, d.limits, m_geometry.plotX0, m_geometry.plotWidth, budget,
                               rects);
    if (rects.empty()) continue;
    budget -= std::min(budget, rects.size());
    const float top = originY + row.y0;
    const float bottom = top + row.height;
    {
      RectBatch batch(dl, rects.size() * 2);
      for (const stats::OverlayRect& r : rects) {
        batch.add(r.x0, top, r.x1, bottom, fill);
        if (r.x1 - r.x0 >= 4.0f) batch.add(r.x0, top, r.x1, top + 2.0f, edge);  // a marker for real instances
      }
    }
    for (const stats::OverlayRect& r : rects) {
      HighlightRectInfo info;
      info.thread = row.thread;
      info.instance = r.instance;
      info.x0 = r.x0;
      info.x1 = r.x1;
      info.count = r.count;
      info.y0 = top;
      info.y1 = bottom;
      info.current = h.current && *h.current == r.instance;
      m_highlightRects.push_back(info);
    }
  }
  m_stats.highlightRects = static_cast<uint32_t>(m_highlightRects.size());
  // The current instance gets its own outline, also when its rect was merged into a run or left out.
  if (h.current && *h.current < h.instances->size()) {
    const analysis::Instance& inst = (*h.instances)[*h.current];
    for (size_t i = visible.first; i < visible.last; ++i) {
      const RowLayout& row = d.layout[i];
      if (row.thread != inst.thread) continue;
      const float x0 = m_geometry.plotX0, w = m_geometry.plotWidth;
      const double a = relTickToX(d.view, toRelative(d.limits, inst.begin), x0, w);
      const double b = relTickToX(d.view, toRelative(d.limits, inst.end), x0, w);
      if (b < x0 || a > x0 + w) break;
      const float xa = static_cast<float>(std::max(a, static_cast<double>(x0)));
      const float xb =
          std::max(static_cast<float>(std::min(b, static_cast<double>(x0 + w))), xa + stats::kMinRectWidth);
      const float top = originY + row.y0;
      dl->AddRect(ImVec2(xa - 1.0f, top), ImVec2(xb + 1.0f, top + row.height), m_palette->overlay, 0.0f, 0,
                  2.0f);
      break;
    }
  }
}

void TimelineWidget::drawRangeOverlays(ImDrawList* dl, const PanelContext& context, float y0, float y1) {
  DocState& d = *m_doc;
  const float x0 = m_geometry.plotX0, w = m_geometry.plotWidth;
  const auto rect = [&](const TickRange& r, ImU32 fill, ImU32 edge) {
    const double a = relTickToX(d.view, toRelative(d.limits, r.t0), x0, w);
    const double b = relTickToX(d.view, toRelative(d.limits, r.t1), x0, w);
    if (b < x0 || a > x0 + w) return;
    const float xa = static_cast<float>(std::max(a, static_cast<double>(x0)));
    const float xb = static_cast<float>(std::min(std::max(b, a + 1.0), static_cast<double>(x0 + w)));
    dl->AddRectFilled(ImVec2(xa, y0), ImVec2(xb, y1), fill);
    if (a >= x0) dl->AddLine(ImVec2(xa, y0), ImVec2(xa, y1), edge);
    if (b <= x0 + w) dl->AddLine(ImVec2(xb, y0), ImVec2(xb, y1), edge);
  };
  if (context.selection && context.selection->state().timeFilter) {
    const ViewFilter& f = *context.selection->state().timeFilter;
    if (restrictsTime(f, d.limits))
      rect({f.t0, f.t1}, rgbaWithAlpha(m_palette->accent, 36), rgbaWithAlpha(m_palette->accent, 200));
  }
  if (m_selection)
    rect(*m_selection, rgbaWithAlpha(m_palette->overlay, 44), rgbaWithAlpha(m_palette->overlay, 220));
}

void TimelineWidget::drawOverview(const PanelContext& context) {
  DocState& d = *m_doc;
  const float ui = std::max(0.5f, ImGui::GetFontSize() / kBaseUi);
  const float height = 26.0f * ui;
  const ImVec2 p0 = ImGui::GetCursorScreenPos();
  const float fullWidth = m_geometry.plotX0 - m_geometry.gutterX0 + m_geometry.plotWidth;
  ImGui::InvisibleButton("##overview", ImVec2(fullWidth, height));
  m_geometry.overviewY0 = p0.y;
  m_geometry.overviewY1 = p0.y + height;
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const float x0 = m_geometry.plotX0, w = m_geometry.plotWidth;

  dl->AddRectFilled(ImVec2(x0, p0.y), ImVec2(x0 + w, p0.y + height), m_palette->laneBg);
  dl->AddText(ImVec2(p0.x + 4.0f, p0.y + (height - ImGui::GetFontSize()) * 0.5f), m_palette->textMuted,
              "Overview");

  // Contents: average Running fraction of the ready threads, recomputed when the width or the number of ready
  // threads changes.
  const analysis::TimelineLod* lod = d.shared->lodIfPrepared();
  const uint32_t cols = std::max<uint32_t>(1, static_cast<uint32_t>(w / 2.0f));
  const size_t ready = lod ? lod->readyThreadCount() : 0;
  if (lod && (d.overviewColumns != cols || d.overviewReady != ready)) {
    d.overviewColumns = cols;
    d.overviewReady = ready;
    d.overview.assign(cols, 0.0f);
    size_t counted = 0;
    analysis::StateBandResult band;
    for (size_t t = 0; t < d.model->threads.size(); ++t) {
      const ThreadIdx th(static_cast<uint32_t>(t));
      if (!lod->threadReady(th)) continue;
      analysis::StateBandQuery q;
      q.thread = th;
      q.t0 = d.limits.traceStart;
      q.t1 = std::max(d.limits.traceEnd, d.limits.traceStart + 1);
      q.pixelWidth = cols;
      if (!lod->stateBands(q, band).ok() || band.pending) continue;
      for (uint32_t c = 0; c < cols && c < band.columns.size(); ++c) d.overview[c] += band.columns[c].running;
      ++counted;
    }
    if (counted > 0) {
      for (float& v : d.overview) v /= static_cast<float>(counted);
    }
  }
  if (!d.overview.empty() && d.overviewColumns == cols) {
    const float colW = w / static_cast<float>(cols);
    for (uint32_t c = 0; c < cols; ++c) {
      const float v = std::min(d.overview[c], 1.0f);
      if (v <= 0.0f) continue;
      const float h = std::max(1.0f, v * (height - 4.0f));
      dl->AddRectFilled(ImVec2(x0 + c * colW, p0.y + height - 2.0f - h),
                        ImVec2(x0 + (c + 1) * colW + 0.5f, p0.y + height - 2.0f), m_palette->states.running);
    }
  }
  // Frame marks are too dense to show here; selection / filter ranges and the viewport indicator are not.
  const auto rangeRect = [&](const TickRange& r, ImU32 fill) {
    const float a = x0 + static_cast<float>(toRelative(d.limits, r.t0) / d.limits.total() * w);
    const float b = x0 + static_cast<float>(toRelative(d.limits, r.t1) / d.limits.total() * w);
    dl->AddRectFilled(ImVec2(a, p0.y), ImVec2(std::max(b, a + 1.0f), p0.y + height), fill);
  };
  if (context.selection && context.selection->state().timeFilter) {
    const ViewFilter& f = *context.selection->state().timeFilter;
    if (restrictsTime(f, d.limits)) rangeRect({f.t0, f.t1}, rgbaWithAlpha(m_palette->accent, 70));
  }
  if (m_selection) rangeRect(*m_selection, rgbaWithAlpha(m_palette->overlay, 70));
  const OverviewRect vp = overviewViewport(d.view, d.limits, x0, w);
  dl->AddRectFilled(ImVec2(vp.x0, p0.y), ImVec2(vp.x1, p0.y + height), rgbaWithAlpha(m_palette->accent, 40));
  dl->AddRect(ImVec2(vp.x0, p0.y), ImVec2(vp.x1, p0.y + height), m_palette->accent);

  const ImGuiIO& io = ImGui::GetIO();
  if (ImGui::IsItemActive() && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
    d.view = overviewDragTo(d.view, d.limits, io.MousePos.x, x0, w);
  }
  if (ImGui::IsItemHovered()) m_anyHovered = true;
}

void TimelineWidget::drawHeader(const PanelContext& context) {
  DocState& d = *m_doc;
  const float ui = std::max(0.5f, ImGui::GetFontSize() / kBaseUi);
  const float rulerH = std::max(18.0f * ui, ImGui::GetFontSize() + 4.0f);
  const float frameH = std::max(14.0f * ui, ImGui::GetFontSize() + 2.0f);
  const ImVec2 p0 = ImGui::GetCursorScreenPos();
  const float fullWidth = m_geometry.plotX0 - m_geometry.gutterX0 + m_geometry.plotWidth;
  ImGui::InvisibleButton("##header", ImVec2(fullWidth, rulerH + frameH),
                         ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonMiddle);
  m_geometry.headerY0 = p0.y;
  m_geometry.headerY1 = p0.y + rulerH + frameH;
  handleViewInput(context, true, false);

  ImDrawList* dl = ImGui::GetWindowDrawList();
  const float x0 = m_geometry.plotX0, w = m_geometry.plotWidth;
  const ImU32 textCol = ImGui::GetColorU32(ImGuiCol_Text);
  dl->PushClipRect(ImVec2(x0, p0.y), ImVec2(x0 + w, p0.y + rulerH + frameH), true);
  dl->AddRectFilled(ImVec2(x0, p0.y), ImVec2(x0 + w, p0.y + rulerH), m_palette->rulerBg);
  dl->AddRectFilled(ImVec2(x0, p0.y + rulerH), ImVec2(x0 + w, p0.y + rulerH + frameH), m_palette->laneBg);

  // Ruler
  const std::vector<RulerTick> ticks = buildRuler(d.view, d.clockHz, w, 90.0 * ui);
  for (const RulerTick& t : ticks) {
    const float x = static_cast<float>(relTickToX(d.view, t.relTick, x0, w));
    const float len = t.major ? rulerH * 0.65f : rulerH * 0.3f;
    dl->AddLine(ImVec2(x, p0.y + rulerH - len), ImVec2(x, p0.y + rulerH), m_palette->textMuted);
    if (t.major) dl->AddText(ImVec2(x + 3.0f, p0.y + 1.0f), textCol, t.label.c_str());
  }

  // Frame marks: vertical ticks with frame numbers, thinned to at least 3 px apart (labels to fit the text).
  m_frameLabels.clear();
  if (m_options.showFrameMarks && !d.frameTicks.empty()) {
    const float charWidth = ImGui::CalcTextSize("0").x;
    for (const FrameMarkItem& m : layoutFrameMarks(d.frameTicks, d.view, d.limits, x0, w, charWidth)) {
      ++m_stats.frameMarksDrawn;
      dl->AddLine(ImVec2(m.x, p0.y + rulerH + 2.0f), ImVec2(m.x, p0.y + rulerH + frameH), m_palette->warn);
      if (m.hasLabel) {
        char text[24];
        std::snprintf(text, sizeof text, "%llu", static_cast<unsigned long long>(m.number));
        dl->AddText(ImVec2(m.x + 2.0f, p0.y + rulerH), m_palette->warn, text);
        m_frameLabels.push_back(m.number);
      }
    }
  }
  drawRangeOverlays(dl, context, p0.y, p0.y + rulerH + frameH);
  dl->PopClipRect();
  dl->AddLine(ImVec2(m_geometry.gutterX0, p0.y + rulerH + frameH), ImVec2(x0 + w, p0.y + rulerH + frameH),
              m_palette->border);
  // WP-67e: the navigation toolbar sits above the thread labels, next to the ruler (submitted after the
  // header button so it takes the clicks of its own area).
  drawNavToolbar(context, m_geometry.gutterX0, p0.y, x0 - 2.0f, p0.y + rulerH + frameH);
}

void TimelineWidget::drawRows(const PanelContext& context) {
  DocState& d = *m_doc;
  const RowGeometry& geom = m_rowGeometry;
  std::vector<uint32_t> depths =
      d.flameDepth;  // unknown (0) depths use the default until the thread is ready
  for (uint32_t& v : depths) {
    if (v == 0) v = kDefaultFlameDepths;
  }
  std::vector<RowExtra> extras;
  if (d.hasScopes) {
    extras.resize(d.model->threads.size());
    for (const ThreadIdx t : d.order) {
      RowExtra& e = extras[t.get()];
      e.mode = rowModeOf(t, true);
      const bool expanded = d.flags[t.get()].expanded;
      e.scopeLines = modeHasScopes(e.mode) && d.scopes.mayHaveScopes(t) ? d.scopes.linesFor(t, expanded) : 0;
    }
  }
  d.layout = layoutRows(d.order, d.flags, depths, geom, extras);
  d.threadsHeight = contentHeight(d.layout, geom);
  d.plots.setVisible(m_options.showPlots);
  d.contentHeight = d.threadsHeight + d.plots.layout(m_globalGeometry).height;
  if (m_scrollToThread.valid()) {
    for (const RowLayout& r : d.layout) {
      if (r.thread != m_scrollToThread) continue;
      // The top of the row (state band and strip) must be visible; a row taller than the view is top-aligned.
      const float shown = std::min(r.height, d.rowsViewHeight);
      if (r.y0 < d.rowsScrollY) {
        m_pendingScrollY = r.y0;
      } else if (r.y0 + shown > d.rowsScrollY + d.rowsViewHeight) {
        m_pendingScrollY = std::max(r.y0 + shown - d.rowsViewHeight, 0.0f);
      }
      break;
    }
    m_scrollToThread = ThreadIdx();
  }

  ImGui::BeginChild("##rows", ImVec2(0, 0), ImGuiChildFlags_None,
                    ImGuiWindowFlags_AlwaysVerticalScrollbar | ImGuiWindowFlags_NoScrollWithMouse |
                        ImGuiWindowFlags_NoMove);
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  const float fullWidth = m_geometry.plotX0 - m_geometry.gutterX0 + m_geometry.plotWidth;
  const float viewH = ImGui::GetWindowHeight();
  ImGui::InvisibleButton("##canvas", ImVec2(fullWidth, std::max(d.contentHeight, 1.0f)),
                         ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonMiddle |
                             ImGuiButtonFlags_MouseButtonRight);
  ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);
  const bool canvasHovered = ImGui::IsItemHovered();
  if (m_pendingScrollY >= 0.0f) {
    ImGui::SetScrollY(m_pendingScrollY);
    m_pendingScrollY = -1.0f;
  }
  const float scrollY = ImGui::GetScrollY();
  d.rowsScrollY = scrollY;
  d.rowsViewHeight = viewH;
  const ImGuiIO& io = ImGui::GetIO();
  m_geometry.rowsContentY0 = origin.y;
  m_geometry.rowsY0 = origin.y + scrollY;
  m_geometry.rowsY1 = origin.y + scrollY + viewH;

  const bool inGutter = io.MousePos.x < m_geometry.plotX0;
  handleViewInput(context, false, inGutter);

  // Right click: row context menu.
  if (canvasHovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
    const Hit hit = hitTest(context, io.MousePos.x, io.MousePos.y);
    if (hit.thread.valid()) {
      m_contextThread = hit.thread;
      ImGui::OpenPopup("##rowmenu");
    }
  }
  if (ImGui::BeginPopup("##rowmenu")) {
    if (m_contextThread.valid() && m_contextThread.get() < d.flags.size()) {
      RowFlags& f = d.flags[m_contextThread.get()];
      const std::string& name = d.model->threads[m_contextThread.get()].name;
      ImGui::TextDisabled("%s", name.empty() ? "(unnamed thread)" : name.c_str());
      ImGui::Separator();
      if (ImGui::MenuItem(f.expanded ? "Collapse" : "Expand")) f.expanded = !f.expanded;
      if (ImGui::MenuItem(f.pinned ? "Unpin" : "Pin to top")) {
        f.pinned = !f.pinned;
        d.orderDirty = true;
      }
      if (ImGui::MenuItem("Hide")) {
        f.hidden = true;
        d.orderDirty = true;
      }
      if (d.hasScopes && ImGui::BeginMenu("Row shows")) {
        if (ImGui::MenuItem("Follow the toolbar", nullptr, !f.mode.has_value())) f.mode.reset();
        for (const RowMode k : {RowMode::Sampled, RowMode::Scopes, RowMode::Both}) {
          if (ImGui::MenuItem(rowModeName(k), nullptr, f.mode == k)) f.mode = k;
        }
        ImGui::EndMenu();
      }
      if (ImGui::MenuItem("Select") && context.selection)
        context.selection->setSelectedThread(m_contextThread);
      // The time range of a live window moves on while a filter's does not, so this is for finished traces.
      if (context.selection && !d.live) {
        ImGui::Separator();
        const std::optional<ViewFilter>& filter = context.selection->state().timeFilter;
        std::vector<ThreadIdx> only;
        if (filter && filter->threads) only = *filter->threads;
        const auto at = std::find(only.begin(), only.end(), m_contextThread);
        const bool isOnlyOne = only.size() == 1 && at != only.end();
        if (ImGui::MenuItem("Analyze only this thread", nullptr, isOnlyOne, !isOnlyOne)) {
          setThreadFilter(*context.selection, {m_contextThread});
        } else if (!only.empty()) {
          if (at == only.end()) {
            if (ImGui::MenuItem("Add to the analyzed threads")) {
              only.push_back(m_contextThread);
              setThreadFilter(*context.selection, only);
            }
          } else if (ImGui::MenuItem("Remove from the analyzed threads", nullptr, false, !isOnlyOne)) {
            only.erase(at);
            setThreadFilter(*context.selection, only);
          }
          if (ImGui::MenuItem("Analyze all threads")) setThreadFilter(*context.selection, {});
        }
      }
    }
    ImGui::EndPopup();
  }

  ImDrawList* dl = ImGui::GetWindowDrawList();
  const RowRange vis = visibleRows(d.layout, scrollY, viewH);
  m_stats.rowsTotal = static_cast<uint32_t>(d.layout.size());
  const ThreadIdx selectedThread =
      context.selection ? context.selection->state().selectedThread : ThreadIdx();
  d.scopes.beginFrame();
  d.scopes.setRecordItems(m_options.recordDrawnItems);
  {
    std::optional<StringIdx> highlighted;
    if (context.selection) {
      const auto& sf = context.selection->state().selectedFunction;
      if (sf && sf->isScope()) highlighted = StringIdx(static_cast<uint32_t>(sf->value));
    }
    d.scopes.setHighlightedId(highlighted);
  }
  for (size_t i = vis.first; i < vis.last; ++i) {
    const RowLayout& row = d.layout[i];
    RowCache& cache = d.rows[row.thread.get()];
    refreshRow(context, row, cache);
    const float top = origin.y + row.y0;
    const bool selected = row.thread == selectedThread;
    dl->AddRectFilled(
        ImVec2(m_geometry.gutterX0, top), ImVec2(m_geometry.plotX0 + m_geometry.plotWidth, top + row.height),
        selected ? m_palette->accentSoft : ((i & 1) ? m_palette->laneBg : m_palette->laneBgAlt));
    drawRowContents(dl, context, i, top, cache);
    ++m_stats.rowsDrawn;
    if (cache.pending) ++m_stats.rowsPending;
  }
  {
    const ScopeFrameStats& ss = d.scopes.frameStats();
    m_stats.scopeRows = ss.rows;
    m_stats.scopeLines = ss.lines;
    m_stats.scopeItems = ss.items;
    m_stats.scopeLabels = ss.labels;
  }
  {
    const bool overCanvas = canvasHovered && m_drag.mode == Drag::Mode::None &&
                            !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId);
    const ImVec2 mouse = io.MousePos;
    drawSection(dl, context, origin.y, overCanvas ? &mouse : nullptr);
  }
  drawInstanceHighlights(dl, context, vis, origin.y);
  drawRangeOverlays(dl, context, m_geometry.rowsY0, m_geometry.rowsY1);

  // Cursor hairline and tooltip.
  if (canvasHovered && !inGutter && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId)) {
    const float x = io.MousePos.x;
    dl->AddLine(ImVec2(x, m_geometry.rowsY0), ImVec2(x, m_geometry.rowsY1),
                rgbaWithAlpha(m_palette->overlay, 60));
  }
  const Hit hit = canvasHovered ? hitTest(context, io.MousePos.x, io.MousePos.y) : Hit{};
  if (canvasHovered) m_anyHovered = true;
  drawWakeArrows(dl, context, hit);
  if (canvasHovered && m_drag.mode == Drag::Mode::None && !ImGui::IsPopupOpen("##rowmenu"))
    drawTooltip(context, hit);
  publishHover(context, hit);
  ImGui::EndChild();
}
namespace {

// WP-67e: a small eye (almond outline and pupil), centred on `c`, half-width 1.3 * r.
void drawEyeIcon(ImDrawList* dl, ImVec2 c, float r, ImU32 color) {
  constexpr int kHalf = 9;
  ImVec2 pts[kHalf * 2];
  for (int i = 0; i < kHalf; ++i) {
    const float u = -1.0f + 2.0f * static_cast<float>(i) / static_cast<float>(kHalf - 1);  // -1 .. 1
    const float y = r * 0.62f * (1.0f - u * u);
    pts[i] = ImVec2(c.x + u * r * 1.3f, c.y - y);
    pts[kHalf * 2 - 1 - i] = ImVec2(c.x + u * r * 1.3f, c.y + y);
  }
  dl->AddPolyline(pts, kHalf * 2, color, ImDrawFlags_Closed, 1.2f);
  dl->AddCircleFilled(c, r * 0.34f, color);
}

void drawPendingLook(ImDrawList* dl, const ThemePalette& p, float x0, float y0, float x1, float y1) {
  dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, y1), p.pendingFill);
  dl->PushClipRect(ImVec2(x0, y0), ImVec2(x1, y1), true);
  const float h = y1 - y0;
  const float phase = std::fmod(static_cast<float>(ImGui::GetTime()) * 20.0f, 16.0f);
  for (float x = x0 - h + phase; x < x1; x += 16.0f) {
    dl->AddLine(ImVec2(x, y1), ImVec2(x + h, y0), p.pendingStripe);
  }
  dl->PopClipRect();
}

}  // namespace

void TimelineWidget::drawRowContents(ImDrawList* dl, const PanelContext& context, size_t layoutIndex,
                                     float rowTop, RowCache& cache) {
  DocState& d = *m_doc;
  const RowGeometry& geom = m_rowGeometry;
  const RowLayout& row = d.layout[layoutIndex];
  const model::TraceModel& model = *d.model;
  const float x0 = m_geometry.plotX0, w = m_geometry.plotWidth;
  const float bandY0 = rowTop + bandTop(geom), bandY1 = bandY0 + geom.bandHeight;
  const float stripY0 = rowTop + stripTop(geom), stripY1 = stripY0 + geom.stripHeight;

  // Gutter label (WP-67e): visibility eye, thread id in muted text, name, expand chevron at the right edge.
  {
    const model::Thread& th = model.threads[row.thread.get()];
    const RowFlags flags = d.flags[row.thread.get()];
    const float em = ImGui::GetFontSize();
    const float gx0 = m_geometry.gutterX0, gx1 = x0 - 4.0f;
    const float textY = rowTop + geom.rowPadding;
    const float cy = textY + em * 0.5f;
    drawEyeIcon(dl, ImVec2(gx0 + em * 1.0f, cy), em * 0.5f, m_palette->textMuted);
    char tid[16];
    std::snprintf(tid, sizeof tid, "%u", th.tid);
    const float tidX = gx0 + em * 1.9f;
    const float nameX = tidX + ImGui::CalcTextSize("000000").x + 4.0f;
    const ImVec4 tidClip(tidX, rowTop, nameX - 2.0f, rowTop + row.height);
    dl->AddText(ImGui::GetFont(), em, ImVec2(tidX, textY), m_palette->textMuted, tid, nullptr, 0.0f,
                &tidClip);
    char name[160];
    std::snprintf(name, sizeof name, "%s%s", flags.pinned ? "* " : "",
                  th.name.empty() ? "thread" : th.name.c_str());
    const ImVec4 nameClip(nameX, rowTop, gx1 - em * 1.5f, rowTop + row.height);
    dl->AddText(ImGui::GetFont(), em, ImVec2(nameX, textY), m_palette->text, name, nullptr, 0.0f, &nameClip);
    const float cx = gx1 - em * 0.7f, r = em * 0.28f;
    if (row.expanded) {
      dl->AddTriangleFilled(ImVec2(cx - r, cy - r * 0.6f), ImVec2(cx + r, cy - r * 0.6f),
                            ImVec2(cx, cy + r * 0.8f), m_palette->textMuted);
    } else {
      dl->AddTriangleFilled(ImVec2(cx - r * 0.6f, cy - r), ImVec2(cx - r * 0.6f, cy + r),
                            ImVec2(cx + r * 0.8f, cy), m_palette->textMuted);
    }
  }

  const bool sampled = modeHasSampled(row.mode);
  dl->PushClipRect(ImVec2(x0, rowTop), ImVec2(x0 + w, rowTop + row.height), true);
  if (cache.pending || cache.band.columns.empty()) {
    drawPendingLook(dl, *m_palette, x0, bandY0, x0 + w, bandY1);
    if (sampled) drawPendingLook(dl, *m_palette, x0, stripY0, x0 + w, stripY1);
  } else {
    // State band: merge neighbouring columns of equal colour into one rectangle.
    {
      const uint32_t cols = static_cast<uint32_t>(cache.band.columns.size());
      const float colW = w / static_cast<float>(cols);
      RectBatch batch(dl, cols);
      uint32_t runStart = 0;
      Color32 runColor = bandColumnColor(cache.band.columns[0], m_palette->states);
      for (uint32_t c = 1; c <= cols; ++c) {
        const Color32 col = c < cols ? bandColumnColor(cache.band.columns[c], m_palette->states) : 0;
        if (c == cols || col != runColor) {
          batch.add(x0 + static_cast<float>(runStart) * colW, bandY0, x0 + static_cast<float>(c) * colW,
                    bandY1, toIm(runColor));
          ++m_stats.rects;
          runStart = c;
          runColor = col;
        }
      }
    }
    // Sample strip.
    const uint32_t scols = static_cast<uint32_t>(cache.strip.columns.size());
    if (scols > 0 && sampled) {
      const float sw = w / static_cast<float>(scols);
      RectBatch batch(dl, scols);
      uint32_t start = 0;
      Color32 cur = stripColumnColor(model, cache.strip.columns[0], m_options.colorMode, context.symbols);
      for (uint32_t c = 1; c <= scols; ++c) {
        const Color32 col =
            c < scols ? stripColumnColor(model, cache.strip.columns[c], m_options.colorMode, context.symbols)
                      : 0;
        if (c == scols || col != cur) {
          if (colorA(cur) != 0) {
            batch.add(x0 + static_cast<float>(start) * sw, stripY0, x0 + static_cast<float>(c) * sw, stripY1,
                      toIm(cur));
            ++m_stats.rects;
          }
          start = c;
          cur = col;
        }
      }
    }
  }
  if (row.expanded && sampled) drawFlame(dl, context, row, rowTop, cache);
  if (row.scopeLines > 0) {
    if (!d.scopes.ready()) ++m_stats.scopeRowsPending;
    d.scopes.drawRow(dl, model, row, geom, rowTop, plotArea(), m_geometry.gutterX0);
  }
  dl->PopClipRect();
}

void TimelineWidget::drawFlame(ImDrawList* dl, const PanelContext& context, const RowLayout& row,
                               float rowTop, const RowCache& cache) {
  DocState& d = *m_doc;
  const RowGeometry& geom = m_rowGeometry;
  const model::TraceModel& model = *d.model;
  const float x0 = m_geometry.plotX0, w = m_geometry.plotWidth;
  if (cache.pending) {
    const float top = rowTop + flameTop(geom);
    drawPendingLook(dl, *m_palette, x0, top, x0 + w,
                    top + static_cast<float>(row.flameDepths) * geom.flameDepthHeight);
    return;
  }
  std::optional<FunctionKey> selected;
  if (context.selection) selected = context.selection->state().selectedFunction;
  const float fontSize = ImGui::GetFontSize();
  ImFont* font = ImGui::GetFont();
  // Pass 1: all rectangles in one batch. Spans that need decoration (labels, selection outline) are noted.
  struct Decor {
    float xa, ya, xb, yb;
    CallstackIdx node;
    Color32 color;
    bool outline, label;
  };
  std::vector<Decor> decor;
  {
    RectBatch batch(dl, cache.flame.spans.size());
    for (const analysis::TimelineSpan& s : cache.flame.spans) {
      const double a = relTickToX(d.view, toRelative(d.limits, s.t0), x0, w);
      const double b = relTickToX(d.view, toRelative(d.limits, s.t1), x0, w);
      const float xa = static_cast<float>(std::max(a, static_cast<double>(x0)));
      float xb = static_cast<float>(std::min(b, static_cast<double>(x0 + w)));
      if (xb <= xa) xb = xa + 1.0f;
      const float ya = rowTop + flameDepthTop(geom, s.depth);
      const float yb = ya + geom.flameDepthHeight - 1.0f;
      const bool merged = !s.node.valid();
      const Color32 color = merged ? m_palette->states.otherWait
                                   : callstackColor(model, s.node, m_options.colorMode, context.symbols,
                                                    FramePosition::NonLeaf, m_palette->states.unknown);
      batch.add(xa, ya, xb, yb, toIm(merged ? scaleBrightness(color, 0.6f) : color));
      ++m_stats.rects;
      ++m_stats.flameSpans;
      const bool outline =
          selected && !merged &&
          functionKeyForNode(model, context.symbols, s.node, FramePosition::NonLeaf) == selected;
      const bool label = !merged && xb - xa > fontSize * 4.0f;
      if (outline || label) decor.push_back({xa, ya, xb, yb, s.node, color, outline, label});
    }
  }
  // Pass 2: outlines and labels.
  uint32_t labels = 0;
  for (const Decor& dc : decor) {
    if (dc.outline)
      dl->AddRect(ImVec2(dc.xa, dc.ya), ImVec2(dc.xb, dc.yb), m_palette->overlay, 0.0f, 0, 2.0f);
    if (dc.label && labels < 48) {
      const std::string text = describeCallstackLeaf(model, dc.node, context.symbols);
      const ImVec4 clip(dc.xa, dc.ya, dc.xb, dc.yb);
      dl->AddText(font, fontSize, ImVec2(dc.xa + 2.0f, dc.ya), toIm(textColorFor(dc.color)), text.c_str(),
                  nullptr, 0.0f, &clip);
      ++labels;
    }
  }
}

// ---------------------------------------------------------------------------------------------------------
// Hit testing, hover, tooltip, click

TimelineWidget::Hit TimelineWidget::hitTest(const PanelContext& context, float mx, float my) const {
  (void)context;
  Hit h;
  if (!m_doc) return h;
  const DocState& d = *m_doc;
  const float cy = my - m_geometry.rowsContentY0;
  const size_t i = rowAt(d.layout, m_rowGeometry, cy);
  if (i == kNoRow) {
    // WP-54: below the thread rows lies the markers / plot section.
    if (cy >= d.threadsHeight && cy < d.contentHeight) {
      h.inSection = true;
      h.sectionY = cy - d.threadsHeight;
      h.inGutter = mx < m_geometry.plotX0;
      h.inPlot = mx >= m_geometry.plotX0 && mx < m_geometry.plotX0 + m_geometry.plotWidth;
      if (h.inPlot)
        h.ts = toAbsolute(d.limits, xToRelTick(d.view, mx, m_geometry.plotX0, m_geometry.plotWidth));
    }
    return h;
  }
  const RowLayout& row = d.layout[i];
  if (cy >= row.y0 + row.height) return h;  // row spacing
  h.layoutIndex = i;
  h.thread = row.thread;
  h.inGutter = mx < m_geometry.plotX0;
  h.inPlot = mx >= m_geometry.plotX0 && mx < m_geometry.plotX0 + m_geometry.plotWidth;
  const RowHit rh = hitRowSection(row, m_rowGeometry, cy - row.y0);
  h.section = rh.section;
  h.depth = rh.depth;
  if (!h.inPlot) return h;
  h.ts = toAbsolute(d.limits, xToRelTick(d.view, mx, m_geometry.plotX0, m_geometry.plotWidth));
  if (rh.section == RowSection::Scope) {  // WP-54: the scope lines have their own data
    h.scopeLine = rh.depth;
    h.pending = !d.scopes.ready();
    h.scope = d.scopes.hit(row, rh.depth, plotArea(), mx);
    return h;
  }
  const RowCache& cache = d.rows[row.thread.get()];
  h.pending = !cache.valid || cache.pending;
  if (!cache.valid || cache.pending) return h;
  const uint32_t col = columnForTick(cache.t0, cache.t1, cache.columns, h.ts);
  if (col < cache.strip.columns.size()) {
    h.stack = cache.strip.columns[col].stack;
    h.share = cache.strip.columns[col].share;
  }
  if (h.section == RowSection::Flame) {
    h.span = findSpanAt(cache.flame.spans, h.depth, h.ts);
    if (h.span && h.span->node.valid()) {
      h.stack = h.span->node;
      h.stackPosition = FramePosition::NonLeaf;
    }
  }
  return h;
}

void TimelineWidget::drawTooltip(const PanelContext& context, const Hit& hit) {
  if (m_doc && hit.inSection) {  // WP-54: markers and plots describe themselves while they are drawn
    const PlotHover& hover = m_doc->plots.hover();
    if (hover.kind != PlotHover::Kind::None && !hover.lines.empty()) {
      m_tooltip = hover.lines;
      ImGui::BeginTooltip();
      for (const std::string& line : m_tooltip) ImGui::TextUnformatted(line.c_str());
      ImGui::EndTooltip();
    }
    return;
  }
  if (!m_doc || hit.layoutIndex == kNoRow || !hit.thread.valid()) return;
  const DocState& d = *m_doc;
  const model::TraceModel& model = *d.model;
  const model::Thread& th = model.threads[hit.thread.get()];
  if (hit.inGutter) {
    ImGui::BeginTooltip();
    ImGui::Text("%s (tid %u)", th.name.empty() ? "(unnamed)" : th.name.c_str(), th.tid);
    const size_t samples = hit.thread.get() < model.samplesByThread.size()
                               ? model.samplesByThread[hit.thread.get()].ts.size()
                               : 0;
    ImGui::Text("%zu samples", samples);
    if (const auto* sums = d.shared->summariesIfReady()) {
      ImGui::Text("Running %s",
                  formatDurationTicks((*sums)[hit.thread.get()].runningTicks, d.clockHz).c_str());
    }
    ImGui::TextDisabled("Double-click: expand   Right-click: menu");
    ImGui::EndTooltip();
    return;
  }
  if (!hit.inPlot) return;
  if (hit.section == RowSection::Scope) {  // WP-54
    if (!d.scopes.ready()) {
      m_tooltip = {"Scopes: pairing the Begin / End events..."};
    } else if (hit.scope) {
      ScopeTooltipInput sin;
      sin.model = &model;
      sin.set = d.scopes.set().get();
      sin.lane = hit.scope->lane;
      sin.track = hit.scope->trackPtr;
      sin.hit = hit.scope->track;
      sin.clockHz = d.clockHz;
      m_tooltip = scopeTooltipLines(sin);
      if (hit.scope->track.count == 1)
        m_tooltip.push_back("Click: select the scope (Call Graph, Function Statistics)");
    }
    if (m_tooltip.empty()) return;
    ImGui::BeginTooltip();
    for (const std::string& line : m_tooltip) ImGui::TextUnformatted(line.c_str());
    ImGui::EndTooltip();
    return;
  }
  TooltipInput in;
  in.model = &model;
  in.symbols = context.symbols;
  in.thread = hit.thread;
  in.ts = hit.ts;
  in.relTimeNs = toRelative(d.limits, hit.ts) * 1e9 / d.clockHz;
  in.nsPerPixel = d.view.span / std::max(1.0f, m_geometry.plotWidth) * 1e9 / d.clockHz;
  in.clockHz = d.clockHz;
  in.pending = hit.pending;
  in.showInteraction = ImGui::GetIO().KeyCtrl;
  in.stack = hit.stack;
  in.share = hit.share;
  if (hit.span) {
    in.hasSpan = true;
    in.spanDepth = hit.span->depth;
    in.spanNode = hit.span->node;
    in.spanTicks = hit.span->t1 - hit.span->t0;
    in.spanMerged = hit.span->mergedCount;
  }
  m_tooltip = tooltipLines(in);
  ImGui::BeginTooltip();
  for (const std::string& line : m_tooltip) ImGui::TextUnformatted(line.c_str());
  ImGui::EndTooltip();
}

void TimelineWidget::publishHover(const PanelContext& context, const Hit& hit) {
  if (!context.selection || !m_doc) return;
  if (hit.inPlot && hit.thread.valid()) {
    HoveredItem item;
    item.kind = hit.stack.valid() ? HoveredItem::Kind::Callstack : HoveredItem::Kind::Time;
    item.thread = hit.thread;
    item.callstack = hit.stack;
    item.function = functionKeyForNode(*m_doc->model, context.symbols, hit.stack, hit.stackPosition);
    m_hoveredScope.reset();
    if (hit.section == RowSection::Scope && hit.scope && hit.scope->track.count == 1) {
      const analysis::ScopeInstance& inst = *hit.scope->trackPtr->instance[hit.scope->track.first];
      item.kind = HoveredItem::Kind::Scope;
      item.function = FunctionKey::scope(inst.id);
      m_hoveredScope = item.function;
    }
    item.ts = hit.ts;
    context.selection->setHovered(item);
    m_hoverPublished = true;
  } else if (m_hoverPublished) {
    context.selection->setHovered(HoveredItem{});
    m_hoverPublished = false;
    m_hoveredScope.reset();
  }
}

void TimelineWidget::applyClick(const PanelContext& context, const Hit& hit) {
  if (!context.selection || !m_doc) return;
  if (hit.inSection) {  // WP-54: the plot group header collapses / expands the plot lanes
    const GlobalLane* lane = globalLaneAt(m_doc->plots.layout(m_globalGeometry), hit.sectionY);
    if (lane && lane->kind == GlobalLane::Kind::PlotsHeader)
      m_doc->plots.setCollapsed(!m_doc->plots.collapsed());
    return;
  }
  if (!hit.thread.valid()) return;
  const float mx = ImGui::GetIO().MousePos.x;
  if (m_navMode == NavMode::Pan && mx >= m_geometry.plotX0)
    return;  // Pan mode: a click on the graph selects nothing
  context.selection->setSelectedThread(hit.thread);
  {
    // WP-67e: the eye at the left of a label hides the thread; the chevron at its right edge expands it.
    const float em = ImGui::GetFontSize();
    if (mx >= m_geometry.gutterX0 && mx < m_geometry.gutterX0 + em * 1.7f) {
      m_doc->flags[hit.thread.get()].hidden = true;
      m_doc->orderDirty = true;
      return;
    }
    if (mx < m_geometry.plotX0 && mx >= m_geometry.plotX0 - em * 2.1f) {
      setExpanded(hit.thread, !flagsOf(hit.thread).expanded);
      return;
    }
  }
  if (hit.section == RowSection::Scope) {  // WP-54: a click on a scope selects it as the function
    if (hit.scope && hit.scope->track.count == 1) {
      const analysis::ScopeInstance& inst = *hit.scope->trackPtr->instance[hit.scope->track.first];
      m_selectedNode = CallstackIdx();
      m_publishedFunction = FunctionKey::scope(inst.id);
      context.selection->setSelectedFunction(m_publishedFunction);
    }
    return;
  }
  if (hit.inPlot && hit.stack.valid()) {
    m_selectedNode = hit.stack;
    m_selectedPosition = hit.stackPosition;
    // Recorded before publishing: the bus callback (onSelectionChanged) must recognise this key as ours.
    m_publishedFunction = functionKeyForNode(*m_doc->model, context.symbols, hit.stack, hit.stackPosition);
    context.selection->setSelectedFunction(m_publishedFunction);
  }
  // WP-46: a click on a Waiting / Ready interval inspects that wait in the Thread Interaction panel.
  if (hit.inPlot && (hit.section == RowSection::Band || hit.section == RowSection::Strip)) {
    if (const auto episode = interaction::episodeAt(*m_doc->model, hit.thread, hit.ts)) {
      context.selection->setSelectedWait(WaitSelection{hit.thread, episode->switchOutTs});
      context.selection->requestPanel(interaction::kThreadInteractionPanelName);
    }
  }
}

// ---------------------------------------------------------------------------------------------------------
// Input

void TimelineWidget::zoomAround(double cursorFrac, double factor) {
  DocState& d = *m_doc;
  d.view = zoomAtCursor(d.view, d.limits, cursorFrac, factor);
}

// Called right after the InvisibleButton of the header or the rows canvas.
void TimelineWidget::handleViewInput(const PanelContext& context, bool header, bool inGutter) {
  DocState& d = *m_doc;
  const ImGuiIO& io = ImGui::GetIO();
  const float x0 = m_geometry.plotX0, w = m_geometry.plotWidth;
  const bool hovered = ImGui::IsItemHovered();
  if (hovered) m_anyHovered = true;

  if (hovered && !inGutter) {
    const float wheelH = io.MouseWheelH + (io.KeyShift ? io.MouseWheel : 0.0f);
    if (wheelH != 0.0f) {
      d.view = panTicks(d.view, d.limits, -static_cast<double>(wheelH) * 0.1 * d.view.span);
    } else if (io.MouseWheel != 0.0f) {
      if (!header && io.KeyCtrl) {
        ImGui::SetScrollY(ImGui::GetScrollY() -
                          io.MouseWheel * 3.0f * (m_rowGeometry.bandHeight + m_rowGeometry.stripHeight));
      } else {
        const double frac = std::clamp(static_cast<double>((io.MousePos.x - x0) / w), 0.0, 1.0);
        zoomAround(frac, std::pow(1.25, static_cast<double>(io.MouseWheel)));
      }
    }
  }

  if (ImGui::IsItemActivated()) {
    m_drag = {};
    m_drag.startX = io.MousePos.x;
    m_drag.fromGutter = !header && inGutter;
    m_drag.fromHeader = header;
    if (!m_drag.fromGutter) {
      if (io.MouseDown[ImGuiMouseButton_Middle]) {
        m_drag.mode = Drag::Mode::Pan;
      } else if (io.MouseDown[ImGuiMouseButton_Left]) {
        m_drag.mode = (header || io.KeyShift || m_navMode == NavMode::Zoom || m_navMode == NavMode::Measure)
                          ? Drag::Mode::Select
                          : Drag::Mode::Pan;
      }
    }
    if (m_drag.fromGutter && io.MouseDown[ImGuiMouseButton_Left] &&
        ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
      const Hit hit = hitTest(context, io.MousePos.x, io.MousePos.y);
      if (hit.thread.valid()) setExpanded(hit.thread, !flagsOf(hit.thread).expanded);
    }
  }
  if (ImGui::IsItemActive()) {
    if (m_drag.mode == Drag::Mode::Pan) {
      if (io.MouseDelta.x != 0.0f) d.view = panPixels(d.view, d.limits, io.MouseDelta.x, w);
      if (std::fabs(io.MousePos.x - m_drag.startX) > 3.0f) m_drag.moved = true;
    } else if (m_drag.mode == Drag::Mode::Select) {
      const auto r = dragRange(d.view, d.limits, m_drag.startX, io.MousePos.x, x0, w);
      if (r) {
        m_selection = r;
        m_drag.moved = true;
      }
    }
  }
  if (ImGui::IsItemDeactivated()) {
    const bool click = !m_drag.moved;
    if (m_navMode == NavMode::Zoom && m_drag.mode == Drag::Mode::Select && m_drag.moved && !header &&
        m_selection) {
      d.view = viewFromRange(d.limits, *m_selection);  // drag-zoom: the range is consumed
      m_selection.reset();
    }
    if (click && !header && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
      const Hit hit = hitTest(context, io.MousePos.x, io.MousePos.y);
      applyClick(context, hit);
    }
    m_drag = {};
  }
}

void TimelineWidget::handleKeys(const PanelContext& context) {
  if (!m_doc) return;
  DocState& d = *m_doc;
  const ImGuiIO& io = ImGui::GetIO();
  if (io.WantTextInput) return;
  // Shortcuts are plain keys (Shift speeds up panning): Ctrl+P, Ctrl+F, Alt+... belong to the application.
  if (io.KeyCtrl || io.KeyAlt || io.KeySuper) return;
  if (!ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && !m_anyHovered) return;
  if (ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId)) return;
  const auto pressed = [](ImGuiKey k) { return ImGui::IsKeyPressed(k, true); };
  const double pan = d.view.span * 0.1 * (io.KeyShift ? 5.0 : 1.0);
  if (pressed(ImGuiKey_LeftArrow) || pressed(ImGuiKey_A)) d.view = panTicks(d.view, d.limits, -pan);
  if (pressed(ImGuiKey_RightArrow) || pressed(ImGuiKey_D)) d.view = panTicks(d.view, d.limits, pan);
  double zoomCenter = 0.5;
  if (m_anyHovered && io.MousePos.x >= m_geometry.plotX0 &&
      io.MousePos.x < m_geometry.plotX0 + m_geometry.plotWidth) {
    zoomCenter = (io.MousePos.x - m_geometry.plotX0) / m_geometry.plotWidth;
  }
  if (pressed(ImGuiKey_W) || pressed(ImGuiKey_Equal) || pressed(ImGuiKey_KeypadAdd))
    zoomAround(zoomCenter, 1.25);
  if (pressed(ImGuiKey_S) || pressed(ImGuiKey_Minus) || pressed(ImGuiKey_KeypadSubtract)) {
    zoomAround(zoomCenter, 0.8);
  }
  if (pressed(ImGuiKey_Home)) fit();
  if (ImGui::IsKeyPressed(ImGuiKey_Z, false)) {
    if (m_selection) {
      d.view = viewFromRange(d.limits, *m_selection);
    } else if (context.selection && context.selection->state().timeFilter) {
      const ViewFilter& f = *context.selection->state().timeFilter;
      d.view = viewFromRange(d.limits, {f.t0, f.t1});
    }
  }
  if (ImGui::IsKeyPressed(ImGuiKey_F, false) && context.selection) applySelectionAsFilter(*context.selection);
  if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) clearSelection(context.selection);

  const float page = std::max(d.rowsViewHeight * 0.9f, 20.0f);
  const float maxScroll = std::max(d.contentHeight - d.rowsViewHeight, 0.0f);
  if (pressed(ImGuiKey_PageDown)) m_pendingScrollY = std::clamp(d.rowsScrollY + page, 0.0f, maxScroll);
  if (pressed(ImGuiKey_PageUp)) m_pendingScrollY = std::max(d.rowsScrollY - page, 0.0f);

  if (context.selection && !d.order.empty()) {
    const ThreadIdx sel = context.selection->state().selectedThread;
    const auto it = std::find(d.order.begin(), d.order.end(), sel);
    const long index = it == d.order.end() ? -1 : static_cast<long>(it - d.order.begin());
    long next = index;
    if (pressed(ImGuiKey_DownArrow)) next = std::min<long>(index + 1, static_cast<long>(d.order.size()) - 1);
    if (pressed(ImGuiKey_UpArrow)) next = std::max<long>(index < 0 ? 0 : index - 1, 0);
    if (next != index) {
      context.selection->setSelectedThread(d.order[static_cast<size_t>(next)]);
      if (static_cast<size_t>(next) < d.layout.size()) {
        const RowLayout& r = d.layout[static_cast<size_t>(next)];
        if (r.y0 < d.rowsScrollY) m_pendingScrollY = r.y0;
        if (r.y0 + r.height > d.rowsScrollY + d.rowsViewHeight) {
          m_pendingScrollY = r.y0 + r.height - d.rowsViewHeight;
        }
      }
    }
    if (sel.valid() && ImGui::IsKeyPressed(ImGuiKey_E, false)) setExpanded(sel, !flagsOf(sel).expanded);
    if (sel.valid() && ImGui::IsKeyPressed(ImGuiKey_P, false)) setPinned(sel, !flagsOf(sel).pinned);
  }
}

// ---------------------------------------------------------------------------------------------------------
// Wake-up arrows (WP-46)

void TimelineWidget::drawWakeArrows(ImDrawList* dl, const PanelContext& context, const Hit& hit) {
  m_arrows.clear();
  if (!m_doc || !context.selection) return;
  const model::TraceModel& model = *m_doc->model;
  std::optional<interaction::WaitEpisode> selected;
  if (const auto& sel = context.selection->state().selectedWait) {
    selected = interaction::episodeStartingAt(model, sel->thread, sel->switchOutTs);
  }
  std::optional<interaction::WaitEpisode> hovered;
  if (hit.inPlot && hit.thread.valid() && m_drag.mode == Drag::Mode::None &&
      (hit.section == RowSection::Band || hit.section == RowSection::Strip)) {
    hovered = interaction::episodeAt(model, hit.thread, hit.ts);
  }
  dl->PushClipRect(ImVec2(m_geometry.gutterX0, m_geometry.rowsY0),
                   ImVec2(m_geometry.plotX0 + m_geometry.plotWidth, m_geometry.rowsY1), true);
  if (selected) drawWakeArrow(dl, context, *selected, true);
  if (hovered &&
      !(selected && selected->thread == hovered->thread && selected->switchOutTs == hovered->switchOutTs)) {
    drawWakeArrow(dl, context, *hovered, false);
  }
  dl->PopClipRect();
}

void TimelineWidget::drawWakeArrow(ImDrawList* dl, const PanelContext& context,
                                   const interaction::WaitEpisode& e, bool selected) {
  (void)context;
  if (!e.hasWaker || !e.hasReadyRec) return;  // nobody is known to have woken the thread
  const DocState& d = *m_doc;
  const std::optional<float> wokenY = bandCenterY(e.thread);
  if (!wokenY) return;  // the woken row is not shown
  const std::optional<float> wakerY = e.wakerThread.valid() ? bandCenterY(e.wakerThread) : std::nullopt;
  const float x0 = m_geometry.plotX0, w = m_geometry.plotWidth;
  const auto xOf = [&](uint64_t ts) {
    return static_cast<float>(relTickToX(d.view, toRelative(d.limits, ts), x0, w));
  };
  interaction::ArrowInput in;
  in.waker = {xOf(e.readyTs), wakerY.value_or(m_geometry.rowsY0)};
  in.woken = {xOf(e.switchInTs), *wokenY};
  in.wakerRowKnown = wakerY.has_value();
  in.clip = {x0, m_geometry.rowsY0, x0 + w, m_geometry.rowsY1};
  const interaction::ArrowGeometry g = interaction::computeArrow(in);

  WakeArrowInfo info;
  info.episode = e;
  info.geometry = g;
  info.selected = selected;
  info.wakerLabel = interaction::threadLabel(*d.model, e.wakerThread, e.wakerTid);
  if (g.wakerHidden && e.wakerThread.valid()) info.wakerLabel += " (hidden)";
  m_arrows.push_back(info);

  const ImU32 color = selected ? m_palette->highlight : rgbaWithAlpha(m_palette->overlay, 230);
  const float thickness = selected ? 2.5f : 1.75f;
  const float head = 7.0f * std::max(0.5f, ImGui::GetFontSize() / kBaseUi);
  if (g.visible) {
    dl->AddLine(
        ImVec2(g.from.x, g.from.y), ImVec2(g.to.x, g.to.y),
        rgbaWithAlpha(m_palette->scheme == ColorScheme::Dark ? makeRgba(0, 0, 0) : makeRgba(255, 255, 255),
                      200),
        thickness + 2.0f);
    dl->AddLine(ImVec2(g.from.x, g.from.y), ImVec2(g.to.x, g.to.y), color, thickness);
    if (!g.fromClipped) dl->AddCircleFilled(ImVec2(g.from.x, g.from.y), 3.0f, color);
    if (!g.toClipped) {
      const interaction::ArrowHead h = interaction::arrowHead(g.from, g.to, head);
      dl->AddTriangleFilled(ImVec2(h.tip.x, h.tip.y), ImVec2(h.left.x, h.left.y),
                            ImVec2(h.right.x, h.right.y), color);
    }
  }
  if (g.markerSide != interaction::EdgeSide::None) {
    const float m = head;
    const ImVec2 p(g.markerPos.x, g.markerPos.y);
    ImVec2 a = p, b, c, text = p;
    switch (g.markerSide) {
      case interaction::EdgeSide::Top:
        b = ImVec2(p.x - m, p.y + m);
        c = ImVec2(p.x + m, p.y + m);
        text = ImVec2(p.x + m + 2.0f, p.y);
        break;
      case interaction::EdgeSide::Bottom:
        b = ImVec2(p.x - m, p.y - m);
        c = ImVec2(p.x + m, p.y - m);
        text = ImVec2(p.x + m + 2.0f, p.y - ImGui::GetFontSize());
        break;
      case interaction::EdgeSide::Left:
        b = ImVec2(p.x + m, p.y - m);
        c = ImVec2(p.x + m, p.y + m);
        text = ImVec2(p.x + m + 2.0f, p.y - ImGui::GetFontSize() * 0.5f);
        break;
      default:  // Right
        b = ImVec2(p.x - m, p.y - m);
        c = ImVec2(p.x - m, p.y + m);
        text = ImVec2(p.x - m - 2.0f - ImGui::CalcTextSize(info.wakerLabel.c_str()).x,
                      p.y - ImGui::GetFontSize() * 0.5f);
        break;
    }
    dl->AddTriangleFilled(a, b, c, color);
    dl->AddText(ImVec2(text.x + 1.0f, text.y + 1.0f),
                m_palette->scheme == ColorScheme::Dark ? makeRgba(0, 0, 0) : makeRgba(255, 255, 255),
                info.wakerLabel.c_str());
    dl->AddText(text, color, info.wakerLabel.c_str());
  }
}

// ---------------------------------------------------------------------------------------------------------
// WP-54: instrumentation lanes, frame graph, plots

PlotArea TimelineWidget::plotArea() const {
  PlotArea a;
  a.x0 = m_geometry.plotX0;
  a.width = m_geometry.plotWidth;
  if (m_doc) {
    a.view = m_doc->view;
    a.limits = m_doc->limits;
    a.clockHz = m_doc->clockHz;
  }
  return a;
}

RowMode TimelineWidget::rowModeOf(ThreadIdx thread, bool hasScopes) const {
  if (!hasScopes || !m_doc) return RowMode::Sampled;
  if (thread.valid() && thread.get() < m_doc->flags.size() && m_doc->flags[thread.get()].mode) {
    return *m_doc->flags[thread.get()].mode;
  }
  return m_options.rowMode;
}

RowMode TimelineWidget::effectiveRowMode(ThreadIdx thread) const {
  return m_doc ? rowModeOf(thread, m_doc->hasScopes) : RowMode::Sampled;
}

void TimelineWidget::setRowMode(ThreadIdx thread, std::optional<RowMode> mode) {
  if (m_doc && thread.valid() && thread.get() < m_doc->flags.size()) m_doc->flags[thread.get()].mode = mode;
}

void TimelineWidget::setGlobalRowMode(RowMode mode) {
  m_options.rowMode = mode;
  if (!m_doc) return;
  for (RowFlags& f : m_doc->flags) f.mode.reset();
}

const RowLayout* TimelineWidget::rowLayoutOf(ThreadIdx thread) const {
  if (!m_doc) return nullptr;
  for (const RowLayout& r : m_doc->layout) {
    if (r.thread == thread) return &r;
  }
  return nullptr;
}

std::optional<float> TimelineWidget::scopeLineCenterY(ThreadIdx thread, uint32_t line) const {
  const RowLayout* r = rowLayoutOf(thread);
  if (!r || line >= r->scopeLines) return std::nullopt;
  return m_geometry.rowsContentY0 + r->y0 + scopeLineTop(*r, m_rowGeometry, line) +
         m_rowGeometry.scopeLineHeight * 0.5f;
}

std::optional<float> TimelineWidget::sectionLaneCenterY(GlobalLane::Kind kind, uint32_t index) const {
  if (!m_doc) return std::nullopt;
  for (const GlobalLane& l : m_doc->plots.layout(m_globalGeometry).lanes) {
    if (l.kind == kind && (kind != GlobalLane::Kind::Plot || l.index == index)) {
      return m_geometry.rowsContentY0 + m_doc->threadsHeight + l.y0 + l.height * 0.5f;
    }
  }
  return std::nullopt;
}

namespace {
ScopeLanesView gNoScopes;
FrameGraphView gNoFrames;
PlotLanesView gNoPlots;
}  // namespace

ScopeLanesView& TimelineWidget::scopeLanes() {
  return m_doc ? m_doc->scopes : gNoScopes;
}
const ScopeLanesView& TimelineWidget::scopeLanes() const {
  return m_doc ? m_doc->scopes : gNoScopes;
}
FrameGraphView& TimelineWidget::frameGraph() {
  return m_doc ? m_doc->frames : gNoFrames;
}
const FrameGraphView& TimelineWidget::frameGraph() const {
  return m_doc ? m_doc->frames : gNoFrames;
}
PlotLanesView& TimelineWidget::plotLanes() {
  return m_doc ? m_doc->plots : gNoPlots;
}
const PlotLanesView& TimelineWidget::plotLanes() const {
  return m_doc ? m_doc->plots : gNoPlots;
}

void TimelineWidget::updateInstrumentation(const PanelContext& context) {
  DocState& d = *m_doc;
  if (d.hasScopes) {
    bool needed = m_options.rowMode != RowMode::Sampled;
    for (size_t i = 0; !needed && i < d.flags.size(); ++i) {
      needed = d.flags[i].mode && *d.flags[i].mode != RowMode::Sampled;
    }
    if (needed) d.scopes.update(context, common::effectiveScopeOptions(context).groupByFiber);
  }
  if (d.hasFrameMarks && m_options.showFrameGraph) d.frames.update(context);
}

void TimelineWidget::drawFrameGraphStrip(const PanelContext& context) {
  DocState& d = *m_doc;
  m_geometry.frameGraphY0 = m_geometry.frameGraphY1 = 0;
  if (!m_options.showFrameGraph || !d.hasFrameMarks) return;
  const float ui = std::max(0.5f, ImGui::GetFontSize() / kBaseUi);
  d.frames.draw(context, *d.model, plotArea(), m_geometry.gutterX0, m_options.frameGraphHeight * ui);
  const FrameGraphView::Rect& r = d.frames.canvasRect();
  m_geometry.frameGraphY0 = r.y0;
  m_geometry.frameGraphY1 = r.y1;
  m_stats.frameBars = static_cast<uint32_t>(d.frames.lastBars().size());
  if (ImGui::IsItemHovered()) m_anyHovered = true;
}

void TimelineWidget::drawSection(ImDrawList* dl, const PanelContext& context, float originY,
                                 const ImVec2* mouse) {
  (void)context;
  DocState& d = *m_doc;
  m_geometry.sectionY0 = originY + d.threadsHeight;
  const GlobalLayout& gl = d.plots.layout(m_globalGeometry);
  if (gl.lanes.empty()) return;
  const float top = originY + d.threadsHeight;
  if (top > m_geometry.rowsY1 || top + gl.height < m_geometry.rowsY0) return;  // off screen
  d.plots.draw(dl, *d.model, plotArea(), top, m_geometry.gutterX0, m_globalGeometry, mouse);
  const PlotFrameStats& ps = d.plots.frameStats();
  m_stats.plotLanes = ps.plotLanes;
  m_stats.plotColumns = ps.plotColumns;
  m_stats.markerTicks = ps.markerTicks;
}

}  // namespace hotvane::viewer::timeline
