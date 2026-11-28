#include <doctest/doctest.h>
#include <kiln/core/assert.h>
#include <kiln/core/log.h>

#include <cstring>
#include <string>
#include <vector>

namespace {

struct AssertCapture {
  int count = 0;
  std::string expr;
  std::string message;
};
AssertCapture g_capture;

bool capture_handler(const kiln::core::AssertInfo& info) {
  ++g_capture.count;
  g_capture.expr = info.expression;
  g_capture.message = info.message;
  return false;  // do not break into the debugger
}

struct ScopedAssertHandler {
  kiln::core::AssertHandler previous;
  ScopedAssertHandler() : previous(kiln::core::set_assert_handler(&capture_handler)) { g_capture = {}; }
  ~ScopedAssertHandler() { kiln::core::set_assert_handler(previous); }
};

struct LogCapture {
  std::vector<std::pair<kiln::core::LogLevel, std::string>> lines;
};
LogCapture g_log;
void log_sink(kiln::core::LogLevel level, const char* /*channel*/, const char* text, void* /*user*/) {
  g_log.lines.emplace_back(level, text);
}

}  // namespace

#if KILN_ASSERTS_ENABLED
TEST_CASE("assert: passing condition does not call the handler") {
  ScopedAssertHandler scoped;
  KILN_ASSERT(1 + 1 == 2);
  KILN_ASSERT_MSG(true, "never shown %d", 1);
  CHECK(g_capture.count == 0);
}

TEST_CASE("assert: failing condition calls the handler with expression and message") {
  ScopedAssertHandler scoped;
  const int value = 3;
  KILN_ASSERT_MSG(value == 4, "value was %d", value);
  REQUIRE(g_capture.count == 1);
  CHECK(g_capture.expr == "value == 4");
  CHECK(g_capture.message == "value was 3");
}

TEST_CASE("assert: verify evaluates its expression in every build") {
  ScopedAssertHandler scoped;
  int side_effect = 0;
  KILN_VERIFY(++side_effect == 1);
  CHECK(side_effect == 1);
  CHECK(g_capture.count == 0);
}

#endif  // KILN_ASSERTS_ENABLED

TEST_CASE("assert: set_assert_handler returns the previous handler") {
  kiln::core::AssertHandler before = kiln::core::set_assert_handler(&capture_handler);
  CHECK(kiln::core::set_assert_handler(before) == &capture_handler);
}

TEST_CASE("log: messages reach a registered sink with formatting") {
  g_log = {};
  const int id = kiln::core::add_log_sink(&log_sink, nullptr);
  KILN_LOG_INFO("test", "hello %s %d", "kiln", 42);
  KILN_LOG_WARN("test", "careful");
  kiln::core::remove_log_sink(id);
  KILN_LOG_INFO("test", "not captured");
  REQUIRE(g_log.lines.size() == 2);
  CHECK(g_log.lines[0].first == kiln::core::LogLevel::Info);
  CHECK(g_log.lines[0].second == "hello kiln 42");
  CHECK(g_log.lines[1].first == kiln::core::LogLevel::Warn);
}

TEST_CASE("log: minimum level filters lower levels") {
  g_log = {};
  const int id = kiln::core::add_log_sink(&log_sink, nullptr);
  const kiln::core::LogLevel old = kiln::core::set_min_log_level(kiln::core::LogLevel::Error);
  KILN_LOG_INFO("test", "filtered");
  KILN_LOG_ERROR("test", "kept");
  kiln::core::set_min_log_level(old);
  kiln::core::remove_log_sink(id);
  REQUIRE(g_log.lines.size() == 1);
  CHECK(g_log.lines[0].second == "kept");
}

TEST_CASE("log: very long messages are truncated, not overflowed") {
  g_log = {};
  const int id = kiln::core::add_log_sink(&log_sink, nullptr);
  std::string big(5000, 'x');
  KILN_LOG_INFO("test", "%s", big.c_str());
  kiln::core::remove_log_sink(id);
  REQUIRE(g_log.lines.size() == 1);
  CHECK(g_log.lines[0].second.size() < big.size());
  CHECK(g_log.lines[0].second.size() >= 1000);
}

TEST_CASE("log: level names") {
  CHECK(std::strcmp(kiln::core::log_level_name(kiln::core::LogLevel::Trace), "trace") == 0);
  CHECK(std::strcmp(kiln::core::log_level_name(kiln::core::LogLevel::Error), "error") == 0);
}
