#include <doctest/doctest.h>
#include <kiln/core/command_line.h>

using kiln::core::CommandLine;

namespace {
const char* kArgs[] = {"sandbox.exe", "--frames", "120", "--screenshot", "out/shot.png", "--headless", "--camera", "face"};
CommandLine make() { return CommandLine{static_cast<int>(std::size(kArgs)), kArgs}; }
}  // namespace

TEST_CASE("command line: flags present and absent") {
  CommandLine cl = make();
  CHECK(cl.has("--headless"));
  CHECK(cl.has("--frames"));
  CHECK_FALSE(cl.has("--dev"));
  CHECK_FALSE(cl.has("sandbox.exe"));  // argv[0] is not an option
}

TEST_CASE("command line: string values") {
  CommandLine cl = make();
  CHECK(cl.value("--screenshot") == std::string_view{"out/shot.png"});
  CHECK(cl.value("--camera") == std::string_view{"face"});
  CHECK(cl.value("--missing").empty());
  CHECK(cl.value("--missing", "fallback") == std::string_view{"fallback"});
  CHECK(cl.value("--headless").empty());  // flag followed by another option has no value
}

TEST_CASE("command line: integer values") {
  CommandLine cl = make();
  CHECK(cl.value_int("--frames", -1) == 120);
  CHECK(cl.value_int("--missing", 7) == 7);
  CHECK(cl.value_int("--camera", 7) == 7);  // not a number -> default
}

TEST_CASE("command line: value at end of argv and negative numbers") {
  const char* args[] = {"app", "--offset", "-5", "--frames"};
  CommandLine cl{4, args};
  CHECK(cl.value_int("--offset", 0) == -5);
  CHECK(cl.value_int("--frames", 3) == 3);  // option with no value
}

TEST_CASE("command line: empty argv") {
  CommandLine cl{0, nullptr};
  CHECK_FALSE(cl.has("--frames"));
  CHECK(cl.value_int("--frames", 10) == 10);
}
