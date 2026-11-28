# Modules are added in dependency order. CLIENT_ONLY modules are skipped when KILN_HEADLESS=ON.
add_subdirectory(core)
add_subdirectory(math)
add_subdirectory(asset)
add_subdirectory(scene)
add_subdirectory(anim)
add_subdirectory(platform)
add_subdirectory(rhi)
add_subdirectory(render)
