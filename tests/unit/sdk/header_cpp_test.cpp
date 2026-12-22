// Compiles the public headers as C++17. With HOTVANE_ENABLED=0 the macros must compile to nothing, so this is
// built without linking the SDK: any reference to a Hotvane_* function would fail to link.
#include <cstdio>

#include <hotvane/hotvane.h>
#include <hotvane/hotvane_loader.h>

#define CHECK(cond)                                                          \
  do {                                                                       \
    if (!(cond)) {                                                           \
      std::fprintf(stderr, "%s:%d: CHECK(%s)\n", __FILE__, __LINE__, #cond); \
      return 1;                                                              \
    }                                                                        \
  } while (0)

static_assert(sizeof(HotvaneSuppressTailCall) == 24, "24-byte tail call suppressor");

static int work() {
  HOTVANE_FUNCTION();
  HOTVANE_SCOPE("a");
  HOTVANE_SCOPE_DATA("b", "payload");
  HOTVANE_SCOPE_COLOR("c", HOTVANE_MAKE_COLOR(1, 2, 3));
  static int lock = 0;
  (void)lock;
  HOTVANE_LOCK_SCOPE(lock, "lock");
  HOTVANE_FRAME("frame", 1);
  return 3;
}

int main() {
#if HOTVANE_ENABLED
  CHECK(HOTVANE_ENABLED == 1);
#else
  CHECK(HOTVANE_ENABLED == 0);
#endif
  CHECK(work() == 3);
  // Scope objects may be named directly in either configuration.
  hotvane::Scope s("direct");
  (void)s;
  return 0;
}
