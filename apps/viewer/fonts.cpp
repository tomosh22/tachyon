#include "viewer/fonts.h"

#include "embedded_fonts.h"

#include <algorithm>
#include <cmath>

namespace hotvane::viewer {

namespace {

constexpr float kFontPixels = 14.0f;  // at scale 1
constexpr int kInterfaceFont = 0, kCodeFont = 1;

// Everything Droid Sans can draw: Latin, Greek, Cyrillic, punctuation, currency and letter-like symbols.
// Names of threads, functions and files may use any of it.
constexpr ImWchar kInterfaceRanges[] = {0x0020, 0x052F, 0x1E00, 0x1FFF, 0x2000, 0x22FF, 0xFB01, 0xFB02, 0};
constexpr ImWchar kCodeRanges[] = {0x0020, 0x024F, 0x2010, 0x2122, 0};

}  // namespace

void loadFonts(float scale) {
  ImFontAtlas* atlas = ImGui::GetIO().Fonts;
  atlas->Clear();
  ImFontConfig config;
  config.OversampleH = 2;
  config.OversampleV = 1;
  config.PixelSnapH = true;
  const float pixels = std::round(kFontPixels * std::clamp(scale, 0.5f, 8.0f));
  atlas->AddFontFromMemoryCompressedTTF(HotvaneInterfaceFont_compressed_data,
                                        static_cast<int>(HotvaneInterfaceFont_compressed_size), pixels,
                                        &config, kInterfaceRanges);
  atlas->AddFontFromMemoryCompressedTTF(HotvaneCodeFont_compressed_data,
                                        static_cast<int>(HotvaneCodeFont_compressed_size), pixels, &config,
                                        kCodeRanges);
  static_assert(kInterfaceFont == 0, "the first font of the atlas is the default");
}

CodeFontScope::CodeFontScope() {
  const ImVector<ImFont*>& fonts = ImGui::GetIO().Fonts->Fonts;
  if (fonts.Size <= kCodeFont) return;
  ImGui::PushFont(fonts[kCodeFont]);
  m_pushed = true;
}

CodeFontScope::~CodeFontScope() {
  if (m_pushed) ImGui::PopFont();
}

}  // namespace hotvane::viewer
