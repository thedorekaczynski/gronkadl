# gronkadl. See docs/architecture.md.
#
#   core       logging, guarded memory, clocks, maths          (no game, no UI)
#   gfx        D3D11 + DirectWrite renderer, input, images     (core)
#   platform   events, settings, config, binds, features        (core)
#   ui         design system and components, the menu shell     (gfx, platform)
#   game       the game's model: schema, entities, view, ...    (core, platform)
#              (features and the app use it; it uses no UI)
#   features   everything a user switches on; self-registering (all of the above)
#   app        the DLL: hooks, threads, the frame               (all)
#   tools      the offline harness and tests
cmake_minimum_required(VERSION 3.28)
project(gronkadl LANGUAGES C CXX RC)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
# The DLL is injected into a process that ships its own CRT: link ours statically.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
# Our code at /W4; a target with GK_THIRD_PARTY set (vendored code) at /W0.
set(GK_OURS "$<AND:$<COMPILE_LANGUAGE:CXX>,$<NOT:$<BOOL:$<TARGET_PROPERTY:GK_THIRD_PARTY>>>>")
add_compile_options(
  $<$<COMPILE_LANGUAGE:CXX>:/utf-8>
  $<${GK_OURS}:/W4>
  $<$<BOOL:$<TARGET_PROPERTY:GK_THIRD_PARTY>>:/W0>
  $<${GK_OURS}:/permissive->
  $<$<COMPILE_LANGUAGE:CXX>:/Zc:__cplusplus>
  $<$<COMPILE_LANGUAGE:CXX>:/EHsc>
  # unreferenced parameter; nameless struct/union; conditional expression is constant
  $<${GK_OURS}:/wd4100>
  $<${GK_OURS}:/wd4201>
  $<${GK_OURS}:/wd4127>)

set(GK_ROOT ${CMAKE_CURRENT_SOURCE_DIR})
include_directories(${GK_ROOT} ${GK_ROOT}/third_party)

# ---- layers -----------------------------------------------------------------
# The build's identity (git hash, uncommitted-changes id), refreshed every
# build; the header only changes when the identity does.
set(GK_GENERATED ${CMAKE_CURRENT_BINARY_DIR}/generated)
add_custom_target(gk_build_info ALL
  COMMAND ${CMAKE_COMMAND} -DSRC=${GK_ROOT} -DOUT=${GK_GENERATED}/build_info.h -P ${GK_ROOT}/tools/build_info.cmake
  BYPRODUCTS ${GK_GENERATED}/build_info.h
  COMMENT "build identity")

add_library(gk_core STATIC
  core/log.cpp core/crash.cpp core/mem.cpp core/clock.cpp core/build.cpp core/resources.cpp)
target_include_directories(gk_core PRIVATE ${GK_GENERATED})
add_dependencies(gk_core gk_build_info)

add_library(gk_gfx STATIC
  gfx/renderer.cpp gfx/text.cpp gfx/input.cpp gfx/images.cpp gfx/gpu_timer.cpp gfx/mesh.cpp gfx/blur.cpp)
target_link_libraries(gk_gfx PUBLIC gk_core d3d11 dxgi d3dcompiler dwrite windowscodecs ole32)

add_library(gk_platform STATIC
  platform/settings.cpp platform/config.cpp platform/binds.cpp platform/events.cpp platform/notice.cpp
  platform/probe.cpp platform/lifecycle.cpp platform/steam.cpp platform/chime.cpp)
target_link_libraries(gk_platform PUBLIC gk_core shell32 winmm)

# The game's model. Pure parts (projection, heroes, hitboxes, rig) have no game memory
# and are covered by gk_tests. An OBJECT library, like the features: some of
# its files only register themselves (game/frame.cpp subscribes to
# ev::frame), and a static library would drop an object nothing references,
# registration and all.
add_library(gk_game OBJECT
  game/engine.cpp game/schema.cpp game/entities.cpp game/local.cpp game/projection.cpp game/screen.cpp game/view.cpp
  game/heroes.cpp game/hitboxes.cpp game/rig.cpp game/rig_plans.cpp game/skeleton.cpp game/roster.cpp game/players.cpp game/world.cpp
  game/frame.cpp game/game.cpp
  game/command.cpp game/angles.cpp game/trace.cpp game/los.cpp game/kit.cpp game/enums.cpp game/modifiers.cpp
  game/modifier_values.cpp game/abilities.cpp game/souls.cpp
  game/convars.cpp game/weapon.cpp game/bullet_speed.cpp game/ballistics.cpp game/motion.cpp game/vdata.cpp
  game/properties.cpp game/camera.cpp game/minimap.cpp game/spread.cpp game/chat.cpp game/orders.cpp
  game/server.cpp game/melee.cpp game/items.cpp game/console.cpp game/casting.cpp game/threats.cpp game/lagcomp.cpp
  game/protobuf.cpp game/netmsg.cpp game/netsend.cpp game/mapline.cpp game/fired.cpp game/hits.cpp game/sounds.cpp game/particles.cpp game/rules.cpp game/net.cpp game/outline.cpp game/material.cpp game/scene.cpp game/midboss.cpp game/screen_fx.cpp game/survival.cpp)
target_link_libraries(gk_game PUBLIC gk_platform gk_minhook)   # gk_minhook: hde64, to decode the trace chain

# Luau (MIT), the script VM: the compiler and VM of release 0.750, vendored in
# third_party/luau by tools/vendor.py.
set(GK_LUAU ${GK_ROOT}/third_party/luau)
file(GLOB GK_LUAU_SOURCES CONFIGURE_DEPENDS
  ${GK_LUAU}/Common/src/*.cpp ${GK_LUAU}/Ast/src/*.cpp ${GK_LUAU}/Bytecode/src/*.cpp
  ${GK_LUAU}/Compiler/src/*.cpp ${GK_LUAU}/VM/src/*.cpp)
add_library(gk_luau STATIC ${GK_LUAU_SOURCES})
set_target_properties(gk_luau PROPERTIES GK_THIRD_PARTY ON)
target_include_directories(gk_luau PUBLIC
  ${GK_LUAU}/Common/include ${GK_LUAU}/Ast/include ${GK_LUAU}/Bytecode/include
  ${GK_LUAU}/Compiler/include ${GK_LUAU}/VM/include)
target_include_directories(gk_luau PRIVATE ${GK_LUAU}/VM/src)

# Scripts: the Luau host on its own thread, the sandbox, permissions and what
# scripts may call (script/host.h). Reads the game's players; draws nothing
# itself (features/scripts replays what scripts draw).
add_library(gk_script STATIC
  script/vm.cpp script/header.cpp script/json.cpp script/net.cpp script/store.cpp script/host.cpp script/steam.cpp script/api.cpp)
target_link_libraries(gk_script PUBLIC gk_platform gk_luau winhttp)

add_library(gk_ui STATIC
  ui/theme.cpp ui/context.cpp ui/layout.cpp ui/controls.cpp ui/field.cpp
  ui/popups.cpp ui/icons.cpp ui/shell.cpp ui/pages.cpp ui/hud.cpp ui/art.cpp ui/items.cpp ui/window.cpp ui/profile.cpp)
target_link_libraries(gk_ui PUBLIC gk_gfx gk_platform user32)

# Features register themselves from static constructors (pages, settings,
# event subscriptions). An OBJECT library links every object file, so none of
# them is dropped for being unreferenced.
file(GLOB_RECURSE GK_FEATURE_SOURCES CONFIGURE_DEPENDS ${GK_ROOT}/features/*.cpp)
add_library(gk_features OBJECT ${GK_FEATURE_SOURCES})
target_link_libraries(gk_features PUBLIC gk_ui gk_game gk_script)

# MinHook (BSD 2-clause), the one native dependency, vendored in third_party/minhook
# at TsudaKageyu/minhook d94c64d32ea37bc4f5ee47d580709f70c6fb6080.
set(GK_MINHOOK ${GK_ROOT}/third_party/minhook)
add_library(gk_minhook STATIC
  ${GK_MINHOOK}/src/hook.c ${GK_MINHOOK}/src/buffer.c ${GK_MINHOOK}/src/trampoline.c ${GK_MINHOOK}/src/hde/hde64.c)
target_include_directories(gk_minhook PUBLIC ${GK_MINHOOK}/include)

# ---- products -----------------------------------------------------------------
# assets.rc embeds these files; the resource compiler's dependency scan doesn't
# see RCDATA, so a changed script or font wouldn't rebuild it without this.
file(GLOB GK_EMBEDDED CONFIGURE_DEPENDS ${GK_ROOT}/scripts/*.lua ${GK_ROOT}/assets/fonts/* ${GK_ROOT}/assets/game_art.png)
set_source_files_properties(${GK_ROOT}/assets/assets.rc PROPERTIES OBJECT_DEPENDS "${GK_EMBEDDED};${GK_ROOT}/core/resource_ids.h")

# The DLL: app/ is the entry, the hooks and the worker; everything else links in.
add_library(gronkadl SHARED
  app/main.cpp app/render.cpp app/input.cpp app/hooks.cpp app/command.cpp app/minimap.cpp app/screen_fx.cpp app/netmsg.cpp app/outline.cpp app/scene.cpp app/los.cpp app/outside.cpp assets/assets.rc
  $<TARGET_OBJECTS:gk_features>)
target_link_libraries(gronkadl PRIVATE gk_ui gk_game gk_script gk_minhook)

add_executable(gk_harness tools/harness.cpp tools/scene.cpp assets/assets.rc $<TARGET_OBJECTS:gk_features>)
target_link_libraries(gk_harness PRIVATE gk_ui gk_game gk_script)

# Checks for what pictures can't show: the log's bounds, the crash handler,
# the event bus's fault isolation, the snapshot handoff, projection, hero
# names and rig checks.
file(GLOB GK_TEST_SOURCES CONFIGURE_DEPENDS ${GK_ROOT}/tools/tests/*.cpp)
# The features' pure decision code (no settings, no pages, no hooks), tested
# against the made-up match in tools/scene. Also in gk_features by the glob.
set(GK_COMBAT_LOGIC
  features/combat/targets.cpp features/aim/pick.cpp features/aim/headshots.cpp features/aim/motion.cpp
  features/aim/hand.cpp features/trigger/logic.cpp features/combat/sight.cpp features/esp/layout.cpp
  features/combat/intercept.cpp features/combat/forecast.cpp features/combat/lead.cpp
  features/combat/sure.cpp features/combat/damage.cpp features/abilities/cast_logic.cpp
  features/abilities/marks_logic.cpp features/abilities/hero_values.cpp features/minimap/logic.cpp features/reload/logic.cpp
  features/combat/incoming.cpp features/parry/logic.cpp features/parry/lunge.cpp features/parry/light_logic.cpp features/combat/threats.cpp features/combat/counter.cpp
  features/combat/sidestep.cpp features/combat/landing.cpp features/combat/timed.cpp features/combat/guards.cpp features/dodge/gate.cpp features/dodge/outcome_logic.cpp features/dodge/order.cpp features/combat/history.cpp
  features/combat/backtrack.cpp features/chams/logic.cpp features/combat/cues.cpp features/combat/fencer.cpp
  features/midboss/logic.cpp
  features/mapdraw/logic.cpp)
add_executable(gk_tests ${GK_TEST_SOURCES} ${GK_COMBAT_LOGIC} launcher/model.cpp tools/scene.cpp)
target_link_libraries(gk_tests PRIVATE gk_platform gk_game gk_script)
# The kit test reads the atlas that ships (assets/game_art.png) from the tree.
target_compile_definitions(gk_tests PRIVATE GK_SOURCE_DIR="${GK_ROOT}")

# The app layer's test: a stand-in game (a window and a D3D11 swap chain) that
# loads the DLL, draws with it, unloads it, and loads it again.
add_executable(gk_host tools/host.cpp)
target_link_libraries(gk_host PRIVATE d3d11 dxgi windowscodecs ole32)
add_dependencies(gk_host gronkadl)

# Loads the DLL into the running game (tools/live.ps1 inject).
add_executable(gk_inject tools/inject.cpp)

# The loader: a small window that starts the game through Steam and loads a
# build into it. Its own drawing (Direct2D on a composition swap chain); the
# decisions are launcher/model, which gk_tests covers.
add_executable(gk_loader WIN32
  loader/main.cpp loader/app.cpp loader/screens.cpp loader/ui.cpp loader/paint.cpp loader/system.cpp
  launcher/model.cpp loader/loader.rc loader/loader.manifest)
set_source_files_properties(${GK_ROOT}/loader/loader.rc PROPERTIES OBJECT_DEPENDS
  "${GK_ROOT}/assets/fonts/Geist-Regular.ttf;${GK_ROOT}/assets/fonts/Geist-Medium.ttf;${GK_ROOT}/assets/fonts/Geist-SemiBold.ttf;${GK_ROOT}/core/resource_ids.h")
target_link_libraries(gk_loader PRIVATE d2d1 dwrite d3d11 dxgi dxguid dcomp windowscodecs ole32 shell32 shcore user32 gdi32 advapi32)
