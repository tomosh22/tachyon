#include "symbols/symbol_provider.h"

namespace hotvane::symbols {

const ResolvedAddress& unresolvedAddress() {
  static const ResolvedAddress kUnresolved{};
  return kUnresolved;
}

}  // namespace hotvane::symbols
