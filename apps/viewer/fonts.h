// The fonts of the interactive viewer: Droid Sans for the interface and Cousine (fixed pitch) for code, both
// embedded in the program. The headless renderer keeps ImGui's built-in bitmap font.
#pragma once

#include <imgui.h>

namespace tachyon::viewer {

// Main-thread only, outside a frame. Replaces the font atlas of the current ImGui context with both fonts,
// drawn for `scale` (1.0: 96 dpi). The renderer has to upload the new atlas afterwards.
void loadFonts(float scale);

// Main-thread only, inside a frame. While it lives, text is drawn in the fixed-pitch font; no effect when
// loadFonts() was never called (the built-in font has a fixed pitch already).
class CodeFontScope {
 public:
  CodeFontScope();
  ~CodeFontScope();
  CodeFontScope(const CodeFontScope&) = delete;
  CodeFontScope& operator=(const CodeFontScope&) = delete;

 private:
  bool m_pushed = false;
};

}  // namespace tachyon::viewer
