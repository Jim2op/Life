#pragma once

#include <kiln/core/platform_defs.h>

namespace kiln::core {

struct AssertInfo {
  const char* expression;
  const char* message;  // formatted message, "" if none
  const char* file;
  int line;
};

// Returns true to request a debugger break at the assert site.
using AssertHandler = bool (*)(const AssertInfo& info);

// Installs a handler (nullptr restores the default) and returns the previous one. Thread-safe.
// The default handler logs the failure, breaks if a debugger is attached, otherwise aborts.
AssertHandler set_assert_handler(AssertHandler handler);

// Called by the macros. Return true if the caller should break into the debugger.
// report_assert_plain takes no message (a null printf format would warn on GCC/Clang).
bool report_assert_plain(const char* expression, const char* file, int line);
bool report_assert(const char* expression, const char* file, int line, const char* format, ...)
    KILN_PRINTF_LIKE(4, 5);

}  // namespace kiln::core

#if KILN_ASSERTS_ENABLED
#define KILN_ASSERT(cond)                                                                        \
  do {                                                                                           \
    if (!(cond) && ::kiln::core::report_assert_plain(#cond, __FILE__, __LINE__)) KILN_DEBUG_BREAK(); \
  } while (0)
#define KILN_ASSERT_MSG(cond, ...)                                                                   \
  do {                                                                                               \
    if (!(cond) && ::kiln::core::report_assert(#cond, __FILE__, __LINE__, __VA_ARGS__)) KILN_DEBUG_BREAK(); \
  } while (0)
// Evaluates `expr` in every build; checks it only when asserts are enabled.
#define KILN_VERIFY(expr) KILN_ASSERT(expr)
#else
#define KILN_ASSERT(cond) ((void)0)
#define KILN_ASSERT_MSG(cond, ...) ((void)0)
#define KILN_VERIFY(expr) ((void)(expr))
#endif
