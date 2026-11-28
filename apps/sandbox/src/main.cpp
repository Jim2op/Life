// Sandbox: the engine test bed.
//   --frames N   run N frames then exit (0 or absent = run until the window closes)
//   --hidden     do not show the window (automated runs)
#include <kiln/core/command_line.h>
#include <kiln/core/version.h>
#include <kiln/platform/window.h>

#include <tracy/Tracy.hpp>

#include <cstdio>

int main(int argc, char** argv) {
  const kiln::core::CommandLine cl{argc, argv};
  const int64_t max_frames = cl.value_int("--frames", 0);

  std::printf("Kiln sandbox %.*s\n", static_cast<int>(kiln::core::version_string().size()),
              kiln::core::version_string().data());

  kiln::platform::Window window;
  kiln::platform::WindowDesc desc;
  desc.title = "Kiln Sandbox";
  desc.hidden = cl.has("--hidden");
  if (!window.open(desc)) return 1;

  int64_t frame = 0;
  while (max_frames <= 0 || frame < max_frames) {
    ZoneScopedN("Frame");
    if (!window.pump_events()) break;
    ++frame;
    FrameMark;
  }

  std::printf("Ran %lld frames\n", static_cast<long long>(frame));
  window.close();
  return 0;
}
