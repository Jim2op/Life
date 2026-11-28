#include <doctest/doctest.h>
#include <kiln/core/version.h>

TEST_CASE("core: version is 0.0.1 and formats as a string") {
  CHECK(kiln::core::kVersionMajor == 0);
  CHECK(kiln::core::kVersionMinor == 0);
  CHECK(kiln::core::kVersionPatch == 1);
  CHECK(kiln::core::version_string() == std::string_view{"0.0.1"});
}
