#include <kiln/core/log.h>

#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <mutex>

namespace kiln::core {

namespace {

struct SinkSlot {
  LogSink sink = nullptr;
  void* user = nullptr;
};

struct LogState {
  std::mutex mutex;
  SinkSlot sinks[kMaxLogSinks];
  bool console = true;
};

LogState& state() {
  static LogState s;  // constructed on first use; no static-order issues
  return s;
}

std::atomic<LogLevel> g_min_level{LogLevel::Info};

}  // namespace

int add_log_sink(LogSink sink, void* user) {
  LogState& s = state();
  std::lock_guard lock(s.mutex);
  for (int i = 0; i < kMaxLogSinks; ++i) {
    if (s.sinks[i].sink == nullptr) {
      s.sinks[i] = {sink, user};
      return i;
    }
  }
  return -1;
}

void remove_log_sink(int id) {
  if (id < 0 || id >= kMaxLogSinks) return;
  LogState& s = state();
  std::lock_guard lock(s.mutex);
  s.sinks[id] = {};
}

void set_console_logging(bool enabled) {
  LogState& s = state();
  std::lock_guard lock(s.mutex);
  s.console = enabled;
}

LogLevel set_min_log_level(LogLevel level) { return g_min_level.exchange(level); }
LogLevel min_log_level() { return g_min_level.load(std::memory_order_relaxed); }

const char* log_level_name(LogLevel level) {
  switch (level) {
    case LogLevel::Trace: return "trace";
    case LogLevel::Debug: return "debug";
    case LogLevel::Info: return "info";
    case LogLevel::Warn: return "warn";
    case LogLevel::Error: return "error";
    case LogLevel::Fatal: return "fatal";
  }
  return "?";
}

void log_write(LogLevel level, const char* channel, const char* format, ...) {
  if (level < min_log_level()) return;
  char text[kMaxLogMessage];
  va_list args;
  va_start(args, format);
  std::vsnprintf(text, sizeof(text), format, args);
  va_end(args);

  LogState& s = state();
  std::lock_guard lock(s.mutex);
  if (s.console) std::fprintf(stderr, "[%s] %s: %s\n", log_level_name(level), channel, text);
  for (const SinkSlot& slot : s.sinks) {
    if (slot.sink != nullptr) slot.sink(level, channel, text, slot.user);
  }
}

}  // namespace kiln::core
