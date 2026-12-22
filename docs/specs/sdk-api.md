<!-- Orchestrator-owned. Part 3.3, kept in sync with sdk/include/hotvane/hotvane.h and hotvane_loader.h. Changes only via orchestrator. -->

### 3.3 Public SDK API (`sdk/include/hotvane/hotvane.h`), version 1
C ABI, C99 / C++17 compatible, self-contained. Names mirror the Performance API so engine integration guides translate directly. The API is frozen (Part 0.3): later changes bump `HOTVANE_API_VERSION`.
```c
#define HOTVANE_API_VERSION 0x00010000
#ifndef HOTVANE_ENABLED  /* default 1 when _WIN32 or __linux__ is defined, else 0 */ #endif
#define HOTVANE_MAKE_COLOR(r,g,b) (((uint32_t)(r)<<24) | ((uint32_t)(g)<<16) | ((uint32_t)(b)<<8) | 0xFFu)   /* 0xRRGGBBAA */
#define HOTVANE_DEFAULT_COLOR 0xFFFFFFFFu
#define HOTVANE_LOCK_COLOR_SENTINEL 0x4C4F43FFu                                      /* reserved: marks a lock-acquire wait */
typedef struct HotvaneSuppressTailCall { uint64_t reserved[3]; } HotvaneSuppressTailCall;   /* 24 bytes, size-checked */
void Hotvane_SetCurrentThreadName(const char* utf8);
void Hotvane_SetCurrentThreadName_N(const char* utf8, uint16_t len);
void Hotvane_BeginEvent(const char* id, const char* data, uint32_t color);           /* id must be a static string; data may be dynamic or NULL */
void Hotvane_BeginEvent_N(const char* id, uint16_t idLen, const char* data, uint16_t dataLen, uint32_t color);
HotvaneSuppressTailCall Hotvane_EndEvent(void);                                      /* returns 24-byte struct to defeat tail calls */
void Hotvane_RegisterFiber(uint64_t fiberId);
void Hotvane_UnregisterFiber(uint64_t fiberId);
void Hotvane_BeginFiberSwitch(uint64_t currentFiber, uint64_t nextFiber);
void Hotvane_EndFiberSwitch(uint64_t fiberId);
/* Hotvane-specific additions */
void Hotvane_FrameMark(const char* name, uint64_t frameNumber);
void Hotvane_Marker(const char* name, const char* data, uint32_t color);
void Hotvane_Plot(const char* name, double value);
void Hotvane_LockAcquireBegin(const void* lockAddr, const char* lockName);           /* BeginEvent, id = lockName or "Hotvane.LockAcquire", data = "0x<hex addr>", color = sentinel */
void Hotvane_LockAcquireEnd(const void* lockAddr);
int  Hotvane_IsConnected(void);                                                      /* 1 when an agent is draining */
int  Hotvane_RequestFlush(const char* reason);                                       /* flight recorder trigger; 1 if a flush was requested, 0 otherwise; see control-protocol.md */
typedef struct HotvaneFunctions { /* exactly one function pointer per function above, in the listed order (16 members) */ } HotvaneFunctions;
typedef int (*Hotvane_GetAPI_Func)(int version, HotvaneFunctions* out);              /* exported as "Hotvane_GetAPI" from hotvane_sdk_shared */
int Hotvane_GetAPI(int version, HotvaneFunctions* out);                              /* 1 and fills `out` only when version == HOTVANE_API_VERSION, else 0 and zero-fills */
```
C++ wrapper: `hotvane::Scope` RAII type (force-inlined so the captured return address lies in the user's function), `hotvane::LockScope` (LockAcquireBegin/End), and macros `HOTVANE_SCOPE(id)`, `HOTVANE_SCOPE_DATA(id,data)`, `HOTVANE_SCOPE_COLOR(id,color)`, `HOTVANE_FUNCTION()`, `HOTVANE_FRAME(name,num)`, `HOTVANE_LOCK_SCOPE(lock,name)` (takes an lvalue and uses its address). With `HOTVANE_ENABLED == 0` the macros expand to `static_assert(true, "")` and `Scope`/`LockScope` are no-op types.

`sdk/include/hotvane/hotvane_loader.h`: header-only `int Hotvane_LoadFrom(const char* path, HotvaneFunctions* out)` (dlopen/LoadLibrary + `Hotvane_GetAPI`); returns 1 on success, zero-fills `out` on any failure; the library is never unloaded on success.

Export control: `HOTVANE_SDK_API` (`__declspec(dllexport)` with `HOTVANE_SDK_BUILD_SHARED`, `dllimport` with `HOTVANE_SDK_USE_SHARED` on Windows when linking the DLL import library; default visibility on GCC/Clang).

Contracts: Begin/End pairs in the same function; `id` pointer identity is used as the interning key (static string requirement); strings UTF-8; maximum `data` length 4096 bytes (truncated); thread-safe; re-entrant from any thread including fibers; no allocation on the hot path after first call per thread. Lock waits are recognised by the colour sentinel (attribution-rules.md, locks).

Runtime environment (implemented in `sdk/src`, see inst-wire.md): `HOTVANE_AGENT_PIPE` (agent address), `HOTVANE_SIDECAR` (sidecar path or `off`), `HOTVANE_DISABLE`, `HOTVANE_RING_KB`. `Hotvane_RequestFlush` performs one synchronous control-channel round trip on the calling thread (after letting the flush thread drain the rings, at most 50 ms) and never runs on the recording hot path.

Measured overhead (WP-51, CI runner): Begin+End connected 46.9 ns Linux / 68 ns Windows (binding gate 80 ns; the 40 ns plan target is dominated by two clock reads), disabled at runtime 4.7 / 16 ns (gate 20 ns).

## Changelog
- 2026-10-25 (WP-50): `HotvaneSuppressTailCall`, `HotvaneFunctions` layout and `Hotvane_GetAPI` semantics, `HOTVANE_ENABLED` default, lock event encoding and sentinel, loader, export control, API freeze.
- 2026-11-03 (WP-60): `Hotvane_RequestFlush` semantics.
- 2026-11-15: clarifications folded in; `LockScope`, runtime environment variables and measured overhead added.
