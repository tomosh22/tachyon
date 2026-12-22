#include "viewer/status/about_dialog.h"

#include "core/version.h"

#include <imgui.h>

namespace tachyon::viewer {

namespace {

constexpr const char* kTitle = "About Tachyon";

constexpr ThirdPartyComponent kComponents[] = {
    {"Dear ImGui", "MIT"},
    {"SDL 2", "zlib"},
    {"fmt", "MIT"},
    {"JSON for Modern C++", "MIT"},
    {"Zstandard", "BSD-3-Clause"},
    {"xxHash", "BSD-2-Clause"},
    {"Zydis / Zycore", "MIT"},
    {"Droid Sans (font)", "Apache-2.0"},
    {"Cousine (font)", "OFL-1.1"},
#ifdef _WIN32
    {"Microsoft DIA SDK runtime (msdia140.dll)", "Microsoft Software License Terms"},
    {"Microsoft Visual C++ runtime", "Microsoft Software License Terms"},
#else
    {"elfutils (libdw, libelf), system library", "LGPL-3.0-or-later or GPL-2.0-or-later"},
    {"libcurl, system library", "curl"},
#endif
};

}  // namespace

std::span<const ThirdPartyComponent> thirdPartyComponents() {
  return kComponents;
}

void AboutDialog::draw() {
  if (!m_open) return;
  if (m_requestOpen) {
    ImGui::OpenPopup(kTitle);
    m_requestOpen = false;
  }
  ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
  bool keepOpen = true;
  if (ImGui::BeginPopupModal(kTitle, &keepOpen,
                             ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize)) {
    ImGui::Text("Tachyon %s", core::versionString());
    ImGui::TextDisabled("Build %s", core::gitRevision());
    ImGui::Spacing();
    ImGui::TextUnformatted("CPU profiler for C++ programs");
    ImGui::SeparatorText("Third-party software");
    if (ImGui::BeginTable("##components", 2, ImGuiTableFlags_SizingFixedFit)) {
      for (const ThirdPartyComponent& c : kComponents) {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(c.name);
        ImGui::TableNextColumn();
        ImGui::TextDisabled("%s", c.licence);
      }
      ImGui::EndTable();
    }
    ImGui::Spacing();
    ImGui::TextDisabled("Full licence texts: THIRD_PARTY_NOTICES.txt in the installation.");
    ImGui::Spacing();
    if (ImGui::Button("Copy version"))
      ImGui::SetClipboardText(core::versionLine("Tachyon").c_str());  // for support requests
    ImGui::SameLine();
    if (ImGui::Button("Close") || ImGui::IsKeyPressed(ImGuiKey_Escape)) keepOpen = false;
    if (!keepOpen) {
      ImGui::CloseCurrentPopup();
      m_open = false;
    }
    ImGui::EndPopup();
  } else if (!m_requestOpen) {
    m_open = false;
  }
}

}  // namespace tachyon::viewer
