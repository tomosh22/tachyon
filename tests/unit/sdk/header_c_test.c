/* Compiles the public headers as C99 (extensions off). With HOTVANE_ENABLED=1 it also links the static SDK
 * and exercises every entry point; with 0 it must build and run without linking the SDK at all. */
#include <stdio.h>

#include <hotvane/hotvane.h>
#include <hotvane/hotvane_loader.h>

#define CHECK(cond)                                                     \
  do {                                                                  \
    if (!(cond)) {                                                      \
      fprintf(stderr, "%s:%d: CHECK(%s)\n", __FILE__, __LINE__, #cond); \
      return 1;                                                         \
    }                                                                   \
  } while (0)

typedef char hotvane_test_functions_size[(sizeof(HotvaneFunctions) == 16 * sizeof(void*)) ? 1 : -1];

int main(void) {
  CHECK(HOTVANE_API_VERSION == 0x00010000);
  CHECK(HOTVANE_MAKE_COLOR(1, 2, 3) == 0x010203FFu);
  CHECK(sizeof(HotvaneSuppressTailCall) == 24);
#if HOTVANE_ENABLED
  {
    HotvaneFunctions fns;
    int x = 0;
    Hotvane_SetCurrentThreadName("main");
    Hotvane_SetCurrentThreadName_N("main", 4);
    Hotvane_BeginEvent("scope", "data", HOTVANE_DEFAULT_COLOR);
    Hotvane_BeginEvent_N("scope2", 6, NULL, 0, HOTVANE_MAKE_COLOR(255, 0, 0));
    (void)Hotvane_EndEvent();
    (void)Hotvane_EndEvent();
    Hotvane_RegisterFiber(1);
    Hotvane_BeginFiberSwitch(1, 2);
    Hotvane_EndFiberSwitch(2);
    Hotvane_UnregisterFiber(1);
    Hotvane_FrameMark("frame", 7);
    Hotvane_Marker("m", NULL, HOTVANE_DEFAULT_COLOR);
    Hotvane_Plot("p", 1.5);
    Hotvane_LockAcquireBegin(&x, "lock");
    Hotvane_LockAcquireEnd(&x);
    CHECK(Hotvane_IsConnected() == 0);
    CHECK(Hotvane_RequestFlush("test") == 0);
    CHECK(Hotvane_GetAPI(HOTVANE_API_VERSION, &fns) == 1);
    CHECK(fns.BeginEvent == &Hotvane_BeginEvent);
    CHECK(Hotvane_GetAPI(HOTVANE_API_VERSION + 1, &fns) == 0);
    CHECK(fns.BeginEvent == 0 && fns.RequestFlush == 0);
  }
#else
  CHECK(HOTVANE_ENABLED == 0);
#endif
  return 0;
}
