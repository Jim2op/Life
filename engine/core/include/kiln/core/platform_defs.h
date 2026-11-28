#pragma once

// Compiler / build configuration macros shared by every module.

#if defined(_MSC_VER)
#define KILN_DEBUG_BREAK() __debugbreak()
#define KILN_FORCEINLINE __forceinline
#else
#define KILN_DEBUG_BREAK() __builtin_trap()
#define KILN_FORCEINLINE inline __attribute__((always_inline))
#endif

// Asserts are on in Debug and RelWithDebInfo, off in Release. Override with -DKILN_ASSERTS_ENABLED=0/1.
#ifndef KILN_ASSERTS_ENABLED
#if !defined(NDEBUG) || defined(KILN_RELWITHDEBINFO)
#define KILN_ASSERTS_ENABLED 1
#else
#define KILN_ASSERTS_ENABLED 0
#endif
#endif

#if defined(__printf_like) || defined(__GNUC__) || defined(__clang__)
#define KILN_PRINTF_LIKE(fmt_index, args_index) __attribute__((format(printf, fmt_index, args_index)))
#else
#define KILN_PRINTF_LIKE(fmt_index, args_index)
#endif
