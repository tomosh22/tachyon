// Linked into sdk_tests (the WP-50 behaviour tests). They exercise the API on the process-wide runtime, so
// give it a harmless configuration before main(): no agent, and a sidecar file in the working directory with
// a fixed name instead of one per pid. (The runtime reads the environment lazily, on the first API call.)
#include "test_env.h"

namespace {
struct SdkTestEnvironment {
  SdkTestEnvironment() {
    hotvane::sdk_testing::setEnv("HOTVANE_AGENT_PIPE", "no-such-agent-for-sdk-tests");
    hotvane::sdk_testing::setEnv("HOTVANE_SIDECAR", "sdk_tests.hotvane-inst");
    hotvane::sdk_testing::unsetEnv("HOTVANE_DISABLE");
  }
};
const SdkTestEnvironment g_environment;
}  // namespace
