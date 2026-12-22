// Help > About Tachyon: product version, build revision, and the third-party components with their licences.
#pragma once

#include <span>

namespace tachyon::viewer {

struct ThirdPartyComponent {
  const char* name;
  const char* licence;
};

// Thread-safe: constant. The components linked into or shipped with the programs on this platform. The full
// licence texts are in THIRD_PARTY_NOTICES.txt of the installation (assembled by cmake/packaging.cmake).
std::span<const ThirdPartyComponent> thirdPartyComponents();

class AboutDialog {
 public:
  // Main-thread only.
  bool isOpen() const { return m_open; }
  void open() {
    m_open = true;
    m_requestOpen = true;
  }
  // Main-thread only. Draws the modal while it is open; call once per frame.
  void draw();

 private:
  bool m_open = false;
  bool m_requestOpen = false;
};

}  // namespace tachyon::viewer
