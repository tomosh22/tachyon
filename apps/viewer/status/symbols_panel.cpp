#include "viewer/status/symbols_panel.h"
#include "viewer/capture/capture_ui.h"
#include "viewer/theme.h"

#include "viewer/document.h"

#include <imgui.h>

#include <algorithm>
#include <optional>
#include <utility>

namespace tachyon::viewer {

SymbolsPanel::SymbolsPanel(SymbolsPanelHost host) : m_host(std::move(host)) {}

std::unique_ptr<IPanel> makeSymbolsPanel(SymbolsPanelHost host) {
  return std::make_unique<SymbolsPanel>(std::move(host));
}

void SymbolsPanel::onDocumentChanged(const Document*) {
  m_haveDocument = false;
  m_referenced.clear();
  m_rows.clear();
  m_summary = {};
}

void SymbolsPanel::onSelectionChanged(const PanelContext& context, const SelectionState& state,
                                      SelectionField field) {
  if (field == SelectionField::PanelRequest && state.panelRequest.name == kName) {
    m_focus = true;
    ++m_focusRequests;
    context.requestRedraw();
  }
}

void SymbolsPanel::update(const PanelContext& context) {
  if (!context.document || !context.symbols) {
    if (m_haveDocument) onDocumentChanged(nullptr);
    return;
  }
  if (!m_haveDocument || context.documentGeneration != m_generation) {
    m_haveDocument = true;
    m_generation = context.documentGeneration;
    m_referenced = referencedModules(context.document->model());
  }
  m_summary = summarizeSymbols(*context.symbols, m_referenced);
  m_rows =
      moduleSymbolRows(context.document->model(), *context.symbols, m_referenced, /*onlyUnresolved=*/true);
}

void SymbolsPanel::copyModuleInfo(const PanelContext& context, const ModuleSymbolRow& row) {
  if (!context.document || !row.module.valid() ||
      row.module.get() >= context.document->model().modules.size())
    return;
  const std::string text = moduleInfoText(context.document->model().modules[row.module.get()], row);
  ImGui::SetClipboardText(text.c_str());
  if (m_host.toast) m_host.toast(ToastLevel::Info, "Copied module info for " + row.name);
}

void SymbolsPanel::draw(const PanelContext& context, bool* open) {
  update(context);
  if (m_focus) {
    ImGui::SetNextWindowFocus();
    m_focus = false;
  }
  ImGui::SetNextWindowSize(ImVec2(680.0f, 320.0f), ImGuiCond_FirstUseEver);
  m_addButton = {};
  if (!ImGui::Begin(name(), open)) {
    ImGui::End();
    return;
  }
  if (!context.document || !context.symbols) {
    ImGui::TextDisabled("No trace open.");
    ImGui::End();
    return;
  }
  if (ImGui::Button("Add symbol path...") && m_host.addSymbolPath) m_host.addSymbolPath();
  const ImVec2 bmin = ImGui::GetItemRectMin(), bmax = ImGui::GetItemRectMax();
  m_addButton = {bmin.x, bmin.y, bmax.x, bmax.y};
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip(
        "Choose a directory (searched for symbol files and *.symbols.json) or a symbols file.\n"
        "Resolution then runs again for all modules.");
  ImGui::SameLine();
  if (ImGui::Button("Add symbol server...")) ImGui::OpenPopup("##server");
  drawServerPopup();
  ImGui::SameLine();
  if (ImGui::Button("Retry all") && m_host.retry) m_host.retry();
  ImGui::SameLine();
  ImGui::Text("%u of %u modules resolved, %u failed", m_summary.resolved, m_summary.total, m_summary.failed);

  if (m_rows.empty()) {
    ImGui::TextDisabled(m_summary.running() ? "Resolving symbols..." : "All modules are resolved.");
  } else {
    constexpr ImGuiTableFlags kFlags = ImGuiTableFlags_RowBg | ImGuiTableFlags_Borders |
                                       ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY |
                                       ImGuiTableFlags_SizingFixedFit;
    const float em = ImGui::GetFontSize();
    const float tableH = std::max(em * 4.0f, ImGui::GetContentRegionAvail().y - em * 6.0f);
    if (ImGui::BeginTable("##unresolved", 4, kFlags, ImVec2(0.0f, tableH))) {
      ImGui::TableSetupScrollFreeze(0, 1);
      ImGui::TableSetupColumn("Module", ImGuiTableColumnFlags_WidthFixed, em * 14.0f);
      ImGui::TableSetupColumn("State", ImGuiTableColumnFlags_WidthFixed, em * 6.0f);
      ImGui::TableSetupColumn("Reason", ImGuiTableColumnFlags_WidthStretch);
      ImGui::TableSetupColumn("Actions", ImGuiTableColumnFlags_WidthFixed, em * 14.0f);
      ImGui::TableHeadersRow();
      std::optional<ModuleSymbolRow> copy;
      bool retry = false;
      for (size_t i = 0; i < m_rows.size(); ++i) {
        const ModuleSymbolRow& r = m_rows[i];
        ImGui::PushID(static_cast<int>(i));
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(r.name.c_str());
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", r.path.c_str());
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(symbolStateName(r.state));
        ImGui::TableNextColumn();
        ImGui::TextWrapped("%s", r.detail.c_str());
        ImGui::TableNextColumn();
        if (ImGui::SmallButton("Retry")) retry = true;
        ImGui::SameLine();
        if (ImGui::SmallButton("Copy module info")) copy = r;
        ImGui::PopID();
      }
      ImGui::EndTable();
      if (retry && m_host.retry) m_host.retry();
      if (copy) copyModuleInfo(context, *copy);
    }
  }

  if (context.settings) drawSources(context);
  ImGui::End();
}

void SymbolsPanel::drawServerPopup() {
  if (!ImGui::BeginPopup("##server")) return;
  const float em = ImGui::GetFontSize();
  if (ImGui::IsWindowAppearing()) {
    m_serverInput.clear();
    m_serverError.clear();
    ImGui::SetKeyboardFocusHere();
  }
  const auto add = [&](const std::string& server) {
    if (m_host.addServer && m_host.addServer(server, m_serverError)) ImGui::CloseCurrentPopup();
  };
  ImGui::TextUnformatted("URL or symbol store directory");
  ImGui::SetNextItemWidth(em * 26.0f);
  const bool enter =
      capture_ui::inputString("##url", m_serverInput, nullptr, ImGuiInputTextFlags_EnterReturnsTrue);
  ImGui::SameLine();
  if (ImGui::Button("Add") || enter) add(m_serverInput);
  if (!m_serverError.empty())
    ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(currentPalette().warn), "%s", m_serverError.c_str());
  ImGui::Separator();
  if (ImGui::Selectable("Microsoft (names of Windows functions)"))
    add("https://msdl.microsoft.com/download/symbols");
  if (ImGui::Selectable("debuginfod.elfutils.org (names of Linux system libraries)"))
    add("https://debuginfod.elfutils.org");
  ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + em * 30.0f);
  ImGui::TextDisabled(
      "A server is asked for every module that is not found on this machine and sees its name and id.");
  ImGui::PopTextWrapPos();
  ImGui::EndPopup();
}

void SymbolsPanel::drawSources(const PanelContext& context) {
  // Removing changes the list that is being drawn: act after the loop.
  std::optional<std::string> remove;
  const auto list = [&](const char* title, const std::vector<std::string>& entries) {
    if (entries.empty()) return;
    ImGui::SeparatorText(title);
    ImGui::PushID(title);
    for (size_t i = 0; i < entries.size(); ++i) {
      ImGui::PushID(static_cast<int>(i));
      if (ImGui::SmallButton("Remove")) remove = entries[i];
      ImGui::SameLine();
      ImGui::TextUnformatted(entries[i].c_str());
      ImGui::PopID();
    }
    ImGui::PopID();
  };
  list("Symbol servers", context.settings->symbolServers);
  if (remove && m_host.removeServer) m_host.removeServer(*remove);
  remove.reset();
  list("Symbol search paths", context.settings->symbolSearchPaths);
  if (remove && m_host.removePath) m_host.removePath(*remove);
  if (!context.settings->symbolSearchPaths.empty()) {
    if (m_host.scanRunning && m_host.scanRunning()) ImGui::TextDisabled("Scanning the search paths...");
    if (m_host.pathProblems) {
      for (const std::string& p : m_host.pathProblems())
        ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(currentPalette().warn), "%s", p.c_str());
    }
  }
}

}  // namespace tachyon::viewer
