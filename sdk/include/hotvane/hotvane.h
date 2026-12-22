/*
 * Hotvane profiler public SDK, API version 1 (C99 / C++17 compatible, self-contained).
 *
 * Contracts (mirroring the Performance API):
 *  - Every Begin must be matched by an End on the same thread, in the same function. The caller's return
 *    address is captured by Begin and used by analysis to splice the scope above the matching frame.
 *  - `id` is interned by pointer identity: it MUST be a string with static storage duration (a literal).
 *    `data` may be dynamic or NULL; it is copied. Maximum data length is 4096 bytes; longer data is
 * truncated.
 *  - All strings are UTF-8. The *_N variants take explicit byte lengths and need no terminator.
 *  - Every function is thread-safe, re-entrant from any thread including fibers, and performs no allocation
 *    on the hot path after the first call on a given thread.
 *  - Hotvane_EndEvent returns a 24-byte struct purely so the compiler cannot turn the call into a tail call.
 *  - Colors are 0xRRGGBBAA; use HOTVANE_MAKE_COLOR or HOTVANE_DEFAULT_COLOR.
 *
 * Lock events: Hotvane_LockAcquireBegin is implemented as Hotvane_BeginEvent whose `data` is the lock address
 * formatted as hex (for example "0x7ffd1234abcd"), whose `id` is `lockName` (must be static) or, if NULL, the
 * reserved id "Hotvane.LockAcquire", and whose color is the reserved sentinel HOTVANE_LOCK_COLOR_SENTINEL
 * (0x4C4F43FF). Analysis recognises lock waits by that color sentinel. Hotvane_LockAcquireEnd ends the event.
 *
 * The API is frozen: do not rename or reorder anything below.
 */
#ifndef HOTVANE_SDK_HOTVANE_H
#define HOTVANE_SDK_HOTVANE_H

#include <stdint.h>

#define HOTVANE_API_VERSION 0x00010000

#ifndef HOTVANE_ENABLED
#if defined(_WIN32) || defined(__linux__)
#define HOTVANE_ENABLED 1
#else
#define HOTVANE_ENABLED 0
#endif
#endif

#define HOTVANE_MAKE_COLOR(r, g, b) \
  (((uint32_t)(r) << 24) | ((uint32_t)(g) << 16) | ((uint32_t)(b) << 8) | 0xFFu)
#define HOTVANE_DEFAULT_COLOR 0xFFFFFFFFu
/* Reserved color marking a lock-acquire wait event (see header comment). */
#define HOTVANE_LOCK_COLOR_SENTINEL 0x4C4F43FFu

/* Export/import control. Define HOTVANE_SDK_BUILD_SHARED when building the shared library, and
 * HOTVANE_SDK_USE_SHARED on Windows when linking against its import library. */
#ifndef HOTVANE_SDK_API
#if defined(_WIN32)
#if defined(HOTVANE_SDK_BUILD_SHARED)
#define HOTVANE_SDK_API __declspec(dllexport)
#elif defined(HOTVANE_SDK_USE_SHARED)
#define HOTVANE_SDK_API __declspec(dllimport)
#else
#define HOTVANE_SDK_API
#endif
#elif defined(__GNUC__) || defined(__clang__)
#define HOTVANE_SDK_API __attribute__((visibility("default")))
#else
#define HOTVANE_SDK_API
#endif
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* 24 bytes, returned by Hotvane_EndEvent to defeat tail-call optimisation. */
typedef struct HotvaneSuppressTailCall {
  uint64_t reserved[3];
} HotvaneSuppressTailCall;

/* C99-compatible compile-time size check (negative array size on failure). */
typedef char
    hotvane_static_assert_suppress_tail_call_is_24_bytes[(sizeof(HotvaneSuppressTailCall) == 24) ? 1 : -1];

HOTVANE_SDK_API void Hotvane_SetCurrentThreadName(const char* utf8);
HOTVANE_SDK_API void Hotvane_SetCurrentThreadName_N(const char* utf8, uint16_t len);
/* id must be a static string; data may be dynamic or NULL. */
HOTVANE_SDK_API void Hotvane_BeginEvent(const char* id, const char* data, uint32_t color);
HOTVANE_SDK_API void Hotvane_BeginEvent_N(const char* id, uint16_t idLen, const char* data, uint16_t dataLen,
                                          uint32_t color);
HOTVANE_SDK_API HotvaneSuppressTailCall Hotvane_EndEvent(void);
HOTVANE_SDK_API void Hotvane_RegisterFiber(uint64_t fiberId);
HOTVANE_SDK_API void Hotvane_UnregisterFiber(uint64_t fiberId);
HOTVANE_SDK_API void Hotvane_BeginFiberSwitch(uint64_t currentFiber, uint64_t nextFiber);
HOTVANE_SDK_API void Hotvane_EndFiberSwitch(uint64_t fiberId);
/* Hotvane-specific additions. */
HOTVANE_SDK_API void Hotvane_FrameMark(const char* name, uint64_t frameNumber);
HOTVANE_SDK_API void Hotvane_Marker(const char* name, const char* data, uint32_t color);
HOTVANE_SDK_API void Hotvane_Plot(const char* name, double value);
HOTVANE_SDK_API void Hotvane_LockAcquireBegin(const void* lockAddr, const char* lockName);
HOTVANE_SDK_API void Hotvane_LockAcquireEnd(const void* lockAddr);
/* Returns 1 when an agent is draining events, else 0. */
HOTVANE_SDK_API int Hotvane_IsConnected(void);
/* Flight-recorder trigger. Returns 1 if a flush was requested, 0 otherwise. */
HOTVANE_SDK_API int Hotvane_RequestFlush(const char* reason);

/* One function pointer per API function, in the order above. */
typedef struct HotvaneFunctions {
  void (*SetCurrentThreadName)(const char* utf8);
  void (*SetCurrentThreadName_N)(const char* utf8, uint16_t len);
  void (*BeginEvent)(const char* id, const char* data, uint32_t color);
  void (*BeginEvent_N)(const char* id, uint16_t idLen, const char* data, uint16_t dataLen, uint32_t color);
  HotvaneSuppressTailCall (*EndEvent)(void);
  void (*RegisterFiber)(uint64_t fiberId);
  void (*UnregisterFiber)(uint64_t fiberId);
  void (*BeginFiberSwitch)(uint64_t currentFiber, uint64_t nextFiber);
  void (*EndFiberSwitch)(uint64_t fiberId);
  void (*FrameMark)(const char* name, uint64_t frameNumber);
  void (*Marker)(const char* name, const char* data, uint32_t color);
  void (*Plot)(const char* name, double value);
  void (*LockAcquireBegin)(const void* lockAddr, const char* lockName);
  void (*LockAcquireEnd)(const void* lockAddr);
  int (*IsConnected)(void);
  int (*RequestFlush)(const char* reason);
} HotvaneFunctions;

/* Exported as "Hotvane_GetAPI" from hotvane_sdk_shared. Returns 1 and fills `out` when version equals
 * HOTVANE_API_VERSION exactly; otherwise returns 0 and zero-fills `out`. */
typedef int (*Hotvane_GetAPI_Func)(int version, HotvaneFunctions* out);
HOTVANE_SDK_API int Hotvane_GetAPI(int version, HotvaneFunctions* out);

#ifdef __cplusplus
} /* extern "C" */
#endif

/* ------------------------------------------------------------------------------------------------------ */
/* C++ wrapper                                                                                             */
/* ------------------------------------------------------------------------------------------------------ */
#ifdef __cplusplus

#if defined(_MSC_VER) && !defined(__clang__)
#define HOTVANE_DETAIL_FORCEINLINE __forceinline
#else
#define HOTVANE_DETAIL_FORCEINLINE inline __attribute__((always_inline))
#endif

namespace hotvane {

#if HOTVANE_ENABLED
/* RAII scope. The constructor is force-inlined so the captured return address lies in the user's function. */
class Scope {
 public:
  HOTVANE_DETAIL_FORCEINLINE Scope(const char* id, const char* data = nullptr,
                                   uint32_t color = HOTVANE_DEFAULT_COLOR) {
    Hotvane_BeginEvent(id, data, color);
  }
  HOTVANE_DETAIL_FORCEINLINE ~Scope() { (void)Hotvane_EndEvent(); }
  Scope(const Scope&) = delete;
  Scope& operator=(const Scope&) = delete;
};

/* RAII lock-wait scope: LockAcquireBegin on construction, LockAcquireEnd on destruction. */
class LockScope {
 public:
  HOTVANE_DETAIL_FORCEINLINE LockScope(const void* lockAddr, const char* name) : m_addr(lockAddr) {
    Hotvane_LockAcquireBegin(lockAddr, name);
  }
  HOTVANE_DETAIL_FORCEINLINE ~LockScope() { Hotvane_LockAcquireEnd(m_addr); }
  LockScope(const LockScope&) = delete;
  LockScope& operator=(const LockScope&) = delete;

 private:
  const void* m_addr;
};
#else
/* No-op stand-ins so code naming the types still compiles when disabled. */
class Scope {
 public:
  Scope(const char*, const char* = nullptr, uint32_t = HOTVANE_DEFAULT_COLOR) {}
};
class LockScope {
 public:
  LockScope(const void*, const char*) {}
};
#endif

}  // namespace hotvane

#define HOTVANE_DETAIL_CAT2(a, b) a##b
#define HOTVANE_DETAIL_CAT(a, b) HOTVANE_DETAIL_CAT2(a, b)

#if HOTVANE_ENABLED
#define HOTVANE_SCOPE(id) ::hotvane::Scope HOTVANE_DETAIL_CAT(hotvaneScope_, __LINE__)(id)
#define HOTVANE_SCOPE_DATA(id, data) ::hotvane::Scope HOTVANE_DETAIL_CAT(hotvaneScope_, __LINE__)(id, data)
#define HOTVANE_SCOPE_COLOR(id, color) \
  ::hotvane::Scope HOTVANE_DETAIL_CAT(hotvaneScope_, __LINE__)(id, nullptr, color)
#define HOTVANE_FUNCTION() HOTVANE_SCOPE(__FUNCTION__)
#define HOTVANE_FRAME(name, num) Hotvane_FrameMark((name), (num))
/* `lock` is an lvalue whose address identifies the lock; `name` should be a static string. */
#define HOTVANE_LOCK_SCOPE(lock, name) \
  ::hotvane::LockScope HOTVANE_DETAIL_CAT(hotvaneLock_, __LINE__)(static_cast<const void*>(&(lock)), (name))
#else
#define HOTVANE_SCOPE(id) static_assert(true, "")
#define HOTVANE_SCOPE_DATA(id, data) static_assert(true, "")
#define HOTVANE_SCOPE_COLOR(id, color) static_assert(true, "")
#define HOTVANE_FUNCTION() static_assert(true, "")
#define HOTVANE_FRAME(name, num) static_assert(true, "")
#define HOTVANE_LOCK_SCOPE(lock, name) static_assert(true, "")
#endif

#endif /* __cplusplus */

#endif /* HOTVANE_SDK_HOTVANE_H */
