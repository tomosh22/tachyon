#include "manifest.h"

#include "sha256.h"

#include <nlohmann/json.hpp>

namespace hotvane::tracegen {

Result<nlohmann::json> manifestEntry(const GenerateReport& report) {
  nlohmann::json entry = nlohmann::json::object();
  for (const auto& p : {report.hotvanePath, report.expectedPath, report.symbolsPath}) {
    HOTVANE_TRY_ASSIGN(std::string hash, sha256File(p));
    entry[p.filename().string()] = hash;
  }
  return entry;
}

}  // namespace hotvane::tracegen
