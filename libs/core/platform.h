// Platform, compiler, and attribute macros. Every macro is always defined to 0 or 1 so code can use `#if`.
#pragma once

#if defined(_WIN32)
#define HOTVANE_PLATFORM_WINDOWS 1
#else
#define HOTVANE_PLATFORM_WINDOWS 0
#endif

#if defined(__linux__)
#define HOTVANE_PLATFORM_LINUX 1
#else
#define HOTVANE_PLATFORM_LINUX 0
#endif

#if defined(_M_X64) || defined(__x86_64__)
#define HOTVANE_ARCH_X64 1
#else
#define HOTVANE_ARCH_X64 0
#endif

#if defined(_MSC_VER) && !defined(__clang__)
#define HOTVANE_COMPILER_MSVC 1
#else
#define HOTVANE_COMPILER_MSVC 0
#endif

#if defined(__clang__)
#define HOTVANE_COMPILER_CLANG 1
#else
#define HOTVANE_COMPILER_CLANG 0
#endif

#if defined(__GNUC__) && !defined(__clang__)
#define HOTVANE_COMPILER_GCC 1
#else
#define HOTVANE_COMPILER_GCC 0
#endif

#if HOTVANE_COMPILER_MSVC
#define HOTVANE_NOINLINE __declspec(noinline)
#define HOTVANE_FORCEINLINE __forceinline
#define HOTVANE_LIKELY(x) (x)
#define HOTVANE_UNLIKELY(x) (x)
#define HOTVANE_RETURN_ADDRESS() _ReturnAddress()
#else
#define HOTVANE_NOINLINE __attribute__((noinline))
#define HOTVANE_FORCEINLINE inline __attribute__((always_inline))
#define HOTVANE_LIKELY(x) __builtin_expect(!!(x), 1)
#define HOTVANE_UNLIKELY(x) __builtin_expect(!!(x), 0)
#define HOTVANE_RETURN_ADDRESS() __builtin_return_address(0)
#endif

#if HOTVANE_COMPILER_MSVC
#include <intrin.h>
#pragma intrinsic(_ReturnAddress)
#endif

namespace hotvane {

// On-disk / protocol platform identifiers (FileHeader.platform, Part 3.1).
enum class PlatformId : unsigned { Windows = 1, Linux = 2 };

// Thread-safe: constant.
constexpr PlatformId currentPlatform() {
#if HOTVANE_PLATFORM_WINDOWS
  return PlatformId::Windows;
#else
  return PlatformId::Linux;
#endif
}

}  // namespace hotvane
