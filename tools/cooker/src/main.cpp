// cooker: source assets -> cooked binaries.
//   cooker --manifest data/cook.json --source data/source --out data/cooked [--force] [--verbose]
#include <kiln/cook/driver.h>
#include <kiln/core/command_line.h>

#include <cstdio>
#include <string>

int main(int argc, char** argv) {
  const kiln::core::CommandLine cl{argc, argv};
  kiln::cook::CookOptions o;
  o.manifest = std::string(cl.value("--manifest", "data/cook.json"));
  o.source_root = std::string(cl.value("--source", "data/source"));
  o.out_root = std::string(cl.value("--out", "data/cooked"));
  o.force = cl.has("--force");
  o.verbose = cl.has("--verbose");
  const kiln::cook::CookStats s = kiln::cook::run_cook(o);
  for (const std::string& e : s.errors) std::fprintf(stderr, "error: %s\n", e.c_str());
  std::printf("cooked %d, up to date %d, failed %d\n", s.cooked, s.skipped, s.failed);
  return s.failed == 0 ? 0 : 1;
}
