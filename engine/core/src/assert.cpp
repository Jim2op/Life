#include <kiln/core/assert.h>
#include <kiln/core/log.h>

#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>

#if defined(_WIN32)
extern "C" __declspec(dllimport) int __stdcall IsDebuggerPresent();
#endif

namespace kiln::core {

namespace {

bool default_handler(const AssertInfo& info) {
  log_write(LogLevel::Fatal, "assert", "%s(%d): assertion failed: %s%s%s", info.file, info.line, info.expression,
            info.message[0] ? " — " : "", info.message);
#if defined(_WIN32)
  if (IsDebuggerPresent()) return true;
#endif
  std::abort();
}

std::atomic<AssertHandler> g_handler{&default_handler};

}  // namespace

AssertHandler set_assert_handler(AssertHandler handler) {
  return g_handler.exchange(handler != nullptr ? handler : &default_handler);
}

bool report_assert_plain(const char* expression, const char* file, int line) {
  const AssertInfo info{expression, "", file, line};
  return g_handler.load()(info);
}

bool report_assert(const char* expression, const char* file, int line, const char* format, ...) {
  char message[512];
  message[0] = '\0';
  if (format != nullptr) {
    va_list args;
    va_start(args, format);
    std::vsnprintf(message, sizeof(message), format, args);
    va_end(args);
  }
  const AssertInfo info{expression, message, file, line};
  return g_handler.load()(info);
}

}  // namespace kiln::core
