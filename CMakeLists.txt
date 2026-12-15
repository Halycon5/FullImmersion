# FullImmersion: a 3D desktop shared with Milk and her agents.
cmake_minimum_required(VERSION 3.25)
project(FullImmersion LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
enable_testing()

# fi_core: the room itself (panels, pointing, layouts). No platform, no GPU: builds and tests anywhere.
add_library(fi_core STATIC src/core/room.cpp src/core/json.cpp src/core/agents.cpp src/core/scene.cpp src/core/map.cpp
            src/core/body.cpp src/core/live.cpp src/core/phone.cpp src/core/shops.cpp src/core/things.cpp
            src/core/sophont.cpp src/core/sophont_eyes.cpp src/core/boards.cpp src/core/tv.cpp
            src/core/tasks.cpp src/core/crowd.cpp src/core/hot.cpp src/core/nav.cpp src/core/artifacts.cpp src/core/mind.cpp src/core/library.cpp
            src/core/spawn.cpp src/core/mover.cpp src/core/hydrus.cpp src/core/radio.cpp)
target_include_directories(fi_core PUBLIC src)
target_link_libraries(fi_core PUBLIC fi_rz)
add_executable(fi_board_tests tests/test_boards.cpp)
target_link_libraries(fi_board_tests PRIVATE fi_core)
add_test(NAME boards COMMAND fi_board_tests)
add_executable(fi_tests tests/test_core.cpp)
target_link_libraries(fi_tests PRIVATE fi_core)
add_test(NAME core COMMAND fi_tests)
add_executable(fi_shop_tests tests/test_shops.cpp)
target_link_libraries(fi_shop_tests PRIVATE fi_core)
add_test(NAME shops COMMAND fi_shop_tests)
add_executable(fi_thing_tests tests/test_things.cpp)
target_link_libraries(fi_thing_tests PRIVATE fi_core)
add_test(NAME things COMMAND fi_thing_tests)
add_executable(fi_mind_tests tests/test_mind.cpp)
target_link_libraries(fi_mind_tests PRIVATE fi_core)
add_test(NAME mind COMMAND fi_mind_tests)
add_executable(fi_library_tests tests/test_library.cpp)
target_link_libraries(fi_library_tests PRIVATE fi_core)
add_test(NAME library COMMAND fi_library_tests)
# A sophont read, worn and walked (needs RZ Engine's avatars: FI_RZ_AVATAR=<its avatars\rzcore>; skipped without).
add_executable(sophont_check tests/sophont_check.cpp)
target_link_libraries(sophont_check PRIVATE fi_core)
add_test(NAME sophont COMMAND sophont_check)

# fi_rz: RZ Engine's sophont, vendored from Halycon5/RZ-Engine-Optimized (src/rz/VENDORED.md says which commit): the
# avatar model and its looks and the patterns they wear (asset/), the body's procedural animation and the player's movement (game/), and what they stand on (core/). No GPU.
include(FetchContent)
set(FETCHCONTENT_QUIET OFF)
FetchContent_Declare(ufbx
  URL https://github.com/ufbx/ufbx/archive/refs/tags/v0.20.0.tar.gz)
FetchContent_Declare(cgltf
  URL https://github.com/jkuhlmann/cgltf/archive/refs/tags/v1.15.tar.gz)
FetchContent_MakeAvailable(ufbx cgltf)
enable_language(C)
add_library(fi_rz STATIC
  ${ufbx_SOURCE_DIR}/ufbx.c src/rz/asset/third_party.c
  src/rz/core/csg.cpp src/rz/core/json.cpp src/rz/core/jobs.cpp
  src/rz/core/brush.cpp src/rz/core/collide.cpp src/rz/game/movement.cpp src/rz/game/climb.cpp
  src/rz/asset/model.cpp src/rz/asset/model_bones.cpp src/rz/asset/model_gltf.cpp src/rz/asset/model_fbx.cpp
  src/rz/asset/avatar_choices.cpp src/rz/asset/avatar_cuts.cpp src/rz/asset/avatar_load.cpp src/rz/asset/avatar_pieces.cpp
  src/rz/asset/body_parts.cpp src/rz/asset/proc_texture.cpp src/rz/asset/proc_texture_maps.cpp
  src/rz/game/body_pose.cpp src/rz/game/gait.cpp src/rz/game/feet.cpp src/rz/game/spring_bones.cpp)
target_include_directories(fi_rz PUBLIC src PRIVATE ${ufbx_SOURCE_DIR} ${cgltf_SOURCE_DIR})
find_package(Threads REQUIRED)
target_link_libraries(fi_rz PUBLIC Threads::Threads)
if(MSVC)  # (RZ's comments are UTF-8; it builds as RZ does)
  target_compile_options(fi_rz PRIVATE /utf-8 /EHsc /permissive- /Zc:__cplusplus /wd4996)
  target_compile_options(fi_core PRIVATE /utf-8 /EHsc)
  target_compile_definitions(fi_rz PRIVATE _CRT_SECURE_NO_WARNINGS NOMINMAX)
endif()
add_executable(fi_tv_tests tests/test_tv.cpp)
target_link_libraries(fi_tv_tests PRIVATE fi_core)
add_test(NAME tv COMMAND fi_tv_tests)
add_executable(fi_radio_tests tests/test_radio.cpp)
target_link_libraries(fi_radio_tests PRIVATE fi_core)
add_test(NAME radio COMMAND fi_radio_tests)
add_executable(fi_artifact_tests tests/test_artifacts.cpp)
target_link_libraries(fi_artifact_tests PRIVATE fi_core)
add_test(NAME artifacts COMMAND fi_artifact_tests)
add_executable(fi_hydrus_tests tests/test_hydrus.cpp)
target_link_libraries(fi_hydrus_tests PRIVATE fi_core)
add_test(NAME hydrus COMMAND fi_hydrus_tests)

if(NOT WIN32)
  message(STATUS "Not Windows: building the core and its tests only.")
  return()
endif()

add_compile_definitions(WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE)
add_compile_options(/W4 /permissive- /utf-8 /EHsc /Zc:__cplusplus)

# OpenXR: headers and the loader. The runtime (SteamVR) is found at run time through the registry.
set(BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(BUILD_API_LAYERS OFF CACHE BOOL "" FORCE)
set(BUILD_CONFORMANCE_TESTS OFF CACHE BOOL "" FORCE)
FetchContent_Declare(OpenXR
  URL https://github.com/KhronosGroup/OpenXR-SDK/archive/refs/tags/release-1.1.43.tar.gz)
FetchContent_MakeAvailable(OpenXR)

# Edge WebView2's SDK (headers and its static loader), for web pages on panels (src/app/web_views.h). The browser
# itself is Windows' own WebView2 Runtime.
FetchContent_Declare(webview2
  URL https://api.nuget.org/v3-flatcontainer/microsoft.web.webview2/1.0.3351.48/microsoft.web.webview2.1.0.3351.48.nupkg
  URL_HASH SHA256=ad98e9d951361e62b6edc137273ec1787242c5c28539c1a101f98a1e07d060f9
  DOWNLOAD_NAME webview2.zip)
FetchContent_MakeAvailable(webview2)

# fi_common: window listing, capture (WGC), input into real windows, D3D11 helpers. No OpenXR here.
add_library(fi_common STATIC
  src/common/desktop.cpp
  src/common/capture.cpp
  src/common/input.cpp
  src/common/capture_watch.cpp
  src/common/media.cpp)
target_include_directories(fi_common PUBLIC src)
target_link_libraries(fi_common PUBLIC fi_core d3d11 dxgi dwmapi windowsapp)

# FullImmersion itself (M1: the flat room; M2: --vr, the same room in the headset).
add_executable(FullImmersion WIN32
  src/app/main.cpp
  src/app/renderer.cpp
  src/app/passthrough.cpp
  src/app/xr.cpp
  src/app/agent_door.cpp
  src/app/cards.cpp
  src/app/live_overlay.cpp
  src/app/phone_screen.cpp
  src/app/shops_app.cpp
  src/app/launch.cpp
  src/app/things_app.cpp
  src/app/radio.cpp
  src/app/boards_view.cpp
  src/app/tv.cpp
  src/app/live_edit.cpp
  src/app/spawn_view.cpp
  src/app/npcs.cpp src/app/npc_looks.cpp
  src/app/customise.cpp
  src/app/web_views.cpp
  src/app/mind_view.cpp src/app/library_view.cpp
  src/app/gallery.cpp)
target_link_libraries(FullImmersion PRIVATE fi_core fi_common openxr_loader d3dcompiler shell32 ole32 ws2_32 bcrypt winmm
                      windowscodecs comdlg32 version winhttp mfplat mfuuid "${webview2_SOURCE_DIR}/build/native/x64/WebView2LoaderStatic.lib")
target_include_directories(FullImmersion PRIVATE "${webview2_SOURCE_DIR}/build/native/include")

# The room end to end with simulated hands (moves the real cursor: run it while nobody's at the PC).
add_executable(e2e_m1 tests/e2e_m1.cpp)
target_link_libraries(e2e_m1 PRIVATE fi_core fi_common shell32 ole32)

# S0's spikes, kept as small tools.
add_executable(s1_capture spikes/s1_capture/main.cpp)
target_link_libraries(s1_capture PRIVATE fi_common)
add_executable(s2_quad spikes/s2_quad/main.cpp)
target_link_libraries(s2_quad PRIVATE fi_common openxr_loader d3dcompiler)
add_executable(s3_input spikes/s3_input/main.cpp)
target_link_libraries(s3_input PRIVATE fi_common)
