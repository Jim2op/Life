#pragma once

#include <kiln/core/platform_defs.h>

#include <cstdint>

namespace kiln::core {

enum class LogLevel : uint8_t { Trace, Debug, Info, Warn, Error, Fatal };

// A sink receives every message at or above the minimum level. `text` is NUL-terminated and only
// valid during the call. Sinks are called under the log lock, one message at a time.
using LogSink = void (*)(LogLevel level, const char* channel, const char* text, void* user);

inline constexpr int kMaxLogSinks = 8;
inline constexpr int kMaxLogMessage = 2048;  // longer messages are truncated

// Returns a sink id (>= 0), or -1 if all slots are taken.
int add_log_sink(LogSink sink, void* user);
void remove_log_sink(int id);

// Console (stderr) output; on by default.
void set_console_logging(bool enabled);

LogLevel set_min_log_level(LogLevel level);  // returns the previous level
LogLevel min_log_level();
const char* log_level_name(LogLevel level);

// Formats into a stack buffer (no heap allocation) and dispatches to sinks. Thread-safe.
void log_write(LogLevel level, const char* channel, const char* format, ...) KILN_PRINTF_LIKE(3, 4);

}  // namespace kiln::core

#define KILN_LOG_AT(level, channel, ...)                                       \
  do {                                                                         \
    if ((level) >= ::kiln::core::min_log_level())                              \
      ::kiln::core::log_write((level), (channel), __VA_ARGS__);                \
  } while (0)
#define KILN_LOG_TRACE(channel, ...) KILN_LOG_AT(::kiln::core::LogLevel::Trace, channel, __VA_ARGS__)
#define KILN_LOG_DEBUG(channel, ...) KILN_LOG_AT(::kiln::core::LogLevel::Debug, channel, __VA_ARGS__)
#define KILN_LOG_INFO(channel, ...) KILN_LOG_AT(::kiln::core::LogLevel::Info, channel, __VA_ARGS__)
#define KILN_LOG_WARN(channel, ...) KILN_LOG_AT(::kiln::core::LogLevel::Warn, channel, __VA_ARGS__)
#define KILN_LOG_ERROR(channel, ...) KILN_LOG_AT(::kiln::core::LogLevel::Error, channel, __VA_ARGS__)
#define KILN_LOG_FATAL(channel, ...) KILN_LOG_AT(::kiln::core::LogLevel::Fatal, channel, __VA_ARGS__)
