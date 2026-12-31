cmake_minimum_required(VERSION 3.24)
project(F12020VR LANGUAGES C CXX ASM_MASM)

# F1_2020.exe is x64, so every native component is (ProJict 6616f74d; DIRT3VR built Win32).
if(NOT WIN32 OR NOT MSVC OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
  message(FATAL_ERROR "F12020VR native components require MSVC x64 (an x64 Native Tools environment, or -A x64)")
endif()
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
find_package(Python3 REQUIRED COMPONENTS Interpreter)
add_subdirectory(.deps/minhook EXCLUDE_FROM_ALL)
set(BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(BUILD_API_LAYERS OFF CACHE BOOL "" FORCE)
set(BUILD_CONFORMANCE_TESTS OFF CACHE BOOL "" FORCE)
set(BUILD_LOADER ON CACHE BOOL "" FORCE)
set(DYNAMIC_LOADER OFF CACHE BOOL "" FORCE)
add_subdirectory(.deps/OpenXR-SDK EXCLUDE_FROM_ALL)
set_property(TARGET openxr_loader PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

execute_process(COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tools/generate_exports.py"
  "$ENV{WINDIR}/System32/d3d11.dll" "${CMAKE_BINARY_DIR}"
  COMMAND_ERROR_IS_FATAL ANY)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS tools/generate_exports.py)
# The DX12 proxy's forwarders (F1_2020_dx12.exe imports dxgi.dll; the VR target since 2026-12-01).
execute_process(COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tools/generate_exports.py"
  "$ENV{WINDIR}/System32/dxgi.dll" "${CMAKE_BINARY_DIR}/dxgi"
  COMMAND_ERROR_IS_FATAL ANY)

# The game-independent VR pieces are built in now; F1 2020's engine hooks join them only after
# their research pins them to the supported executable (docs/research).
set(F12020VR_VR_SOURCES src/xr_runtime.cpp src/texture_presenter.cpp src/seat_panel.cpp
  src/frame_timing.cpp src/gpu_usage.cpp src/performance_display.cpp src/screen_vr.cpp src/cockpit_vr.cpp
  src/game_hooks_x64.asm)

function(add_proxy target)
  add_library(${target} SHARED src/proxy.cpp src/diagnostics.cpp src/screenshot.cpp ${F12020VR_VR_SOURCES}
    "${CMAKE_BINARY_DIR}/forwarders_x64.asm" "${CMAKE_BINARY_DIR}/exports.def")
  target_include_directories(${target} PRIVATE src "${CMAKE_BINARY_DIR}")
  target_compile_definitions(${target} PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX XR_USE_PLATFORM_WIN32 XR_USE_GRAPHICS_API_D3D11 XR_USE_GRAPHICS_API_D3D12)
  # C++ only: ml64 rejects /EHsc and /W4 for the generated forwarders.
  target_compile_options(${target} PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/W4> $<$<COMPILE_LANGUAGE:CXX>:/EHsc>)
  # GDI+ draws only the seat menu panel; it loads when the panel is first drawn.
  target_link_libraries(${target} PRIVATE minhook bcrypt openxr_loader d3dcompiler.lib gdiplus.lib delayimp.lib dxguid.lib pdh.lib)
  target_link_options(${target} PRIVATE /DELAYLOAD:gdiplus.dll)
endfunction()
add_proxy(d3d11)
# Research-only proxy for bounded desktop diagnostics; never packaged.
add_proxy(d3d11_research)
target_sources(d3d11_research PRIVATE src/research_patch.cpp src/research_observer_x64.asm src/research_calls_x64.asm)
target_compile_definitions(d3d11_research PRIVATE F12020VR_RESEARCH_PATCHES)
set_target_properties(d3d11_research PROPERTIES OUTPUT_NAME d3d11 RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin/research" LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin/research" ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib/research" PDB_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin/research")

# AMD FidelityFX Super Resolution 1 (fsr_upscale.*): src/fsr_upscale.hlsl compiled twice by the Windows SDK's fxc
# (on PATH in the MSVC environment) into byte arrays, EASU and RCAS.
find_program(FXC_EXECUTABLE fxc REQUIRED)
set(FSR_INCLUDE "${CMAKE_SOURCE_DIR}/.deps/FidelityFX-FSR/ffx-fsr")
set(FSR_SHADERS "${CMAKE_BINARY_DIR}/fsr")
file(MAKE_DIRECTORY "${FSR_SHADERS}")
foreach(pass EASU RCAS)
  string(TOLOWER ${pass} name)
  add_custom_command(OUTPUT "${FSR_SHADERS}/fsr_${name}_cs.h"
    COMMAND "${FXC_EXECUTABLE}" /nologo /T cs_5_1 /E main /O3 /Qstrip_debug /D FSR_${pass}=1 /I "${FSR_INCLUDE}"
      /Vn g_fsr${pass} /Fh "${FSR_SHADERS}/fsr_${name}_cs.h" "${CMAKE_SOURCE_DIR}/src/fsr_upscale.hlsl"
    DEPENDS "${CMAKE_SOURCE_DIR}/src/fsr_upscale.hlsl" "${FSR_INCLUDE}/ffx_a.h" "${FSR_INCLUDE}/ffx_fsr1.h" VERBATIM)
endforeach()
add_custom_target(fsr_shaders DEPENDS "${FSR_SHADERS}/fsr_easu_cs.h" "${FSR_SHADERS}/fsr_rcas_cs.h")

# Frame generation's reprojection (frame_reprojection.*): src/frame_reprojection.hlsl, one blob per pass.
set(REPROJECT_SHADERS "${CMAKE_BINARY_DIR}/reproject")
file(MAKE_DIRECTORY "${REPROJECT_SHADERS}")
set(REPROJECT_HEADERS)
foreach(pass Clear Splat Fill Resolve)
  string(TOLOWER ${pass} name)
  add_custom_command(OUTPUT "${REPROJECT_SHADERS}/reproject_${name}_cs.h"
    COMMAND "${FXC_EXECUTABLE}" /nologo /T cs_5_1 /E ${name} /O3 /Qstrip_debug /WX
      /Vn g_reproject${pass} /Fh "${REPROJECT_SHADERS}/reproject_${name}_cs.h" "${CMAKE_SOURCE_DIR}/src/frame_reprojection.hlsl"
    DEPENDS "${CMAKE_SOURCE_DIR}/src/frame_reprojection.hlsl" VERBATIM)
  list(APPEND REPROJECT_HEADERS "${REPROJECT_SHADERS}/reproject_${name}_cs.h")
endforeach()
add_custom_target(reproject_shaders DEPENDS ${REPROJECT_HEADERS})

# The DX12 proxy: dxgi.dll beside F1_2020_dx12.exe. Built into bin/dx12 so that the test programs in bin keep
# loading the system dxgi.dll.
add_library(f12020vr_dxgi SHARED src/proxy_dxgi.cpp src/dx12_observer.cpp src/background_play.cpp
  src/screen_vr12.cpp src/d3d12_copy.cpp src/xr_runtime.cpp src/screenshot.cpp src/cockpit_vr.cpp src/game_hooks_x64.asm
  src/video_playback.cpp src/dx12_draw_recorder.cpp src/dx12_frame_map.cpp src/hud_redirect.cpp src/scene_constants.cpp
  src/vr_menu_panel.cpp src/vr_menu_input.cpp src/frame_timing12.cpp src/gpu_usage.cpp src/cpu_usage.cpp src/performance_display.cpp src/steady_camera.cpp src/dlss_settings.cpp src/direct_start.cpp src/direct_start_x64.asm src/research_wheel.cpp src/research_wheel_x64.asm src/research_controllers.cpp src/research_controllers_x64.asm src/research_game_log.cpp src/research_game_log_x64.asm src/cockpit_wheel.cpp src/cockpit_wheel_x64.asm src/rumble.cpp src/eye_time.cpp src/research_threads.cpp src/fsr_upscale.cpp src/wheel_instances.cpp src/last_frame.cpp src/research_last_frame.cpp src/frame_reprojection.cpp
  src/wheel_surface.cpp src/wheel_surface_x64.asm
  "${CMAKE_BINARY_DIR}/dxgi/forwarders_x64.asm" "${CMAKE_BINARY_DIR}/dxgi/exports.def")
target_include_directories(f12020vr_dxgi PRIVATE src "${CMAKE_BINARY_DIR}/dxgi" "${FSR_SHADERS}" "${FSR_INCLUDE}" "${REPROJECT_SHADERS}")
add_dependencies(f12020vr_dxgi fsr_shaders reproject_shaders)
target_compile_definitions(f12020vr_dxgi PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX XR_USE_PLATFORM_WIN32 XR_USE_GRAPHICS_API_D3D11 XR_USE_GRAPHICS_API_D3D12)
target_compile_options(f12020vr_dxgi PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/W4> $<$<COMPILE_LANGUAGE:CXX>:/EHsc>)
# GDI+ draws only the seat and HUD menu's panel; it loads when the panel is first drawn.
target_link_libraries(f12020vr_dxgi PRIVATE minhook bcrypt openxr_loader dxguid.lib dinput8.lib gdiplus.lib delayimp.lib pdh.lib)
target_link_options(f12020vr_dxgi PRIVATE /DELAYLOAD:gdiplus.dll)
set_target_properties(f12020vr_dxgi PROPERTIES OUTPUT_NAME dxgi RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin/dx12"
  LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin/dx12" ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib/dx12" PDB_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin/dx12")

add_executable(runtime_probe src/runtime_probe.cpp)
set_target_properties(runtime_probe PROPERTIES OUTPUT_NAME "F12020VR.RuntimeProbe")
target_compile_definitions(runtime_probe PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX XR_USE_PLATFORM_WIN32 XR_USE_GRAPHICS_API_D3D11)
target_compile_options(runtime_probe PRIVATE /W4 /EHsc)
target_link_libraries(runtime_probe PRIVATE openxr_loader)

# The tests are kept in the development checkout only (not published), so a fresh clone builds
# the game files and installer without them.
if(EXISTS "${CMAKE_SOURCE_DIR}/tests/native")
  set(F12020VR_TESTS_PRESENT ON)
else()
  set(F12020VR_TESTS_PRESENT OFF)
endif()
option(F12020VR_BUILD_NATIVE_TESTS "Build synthetic D3D11 tests (never installed with the game)" ${F12020VR_TESTS_PRESENT})
if(F12020VR_BUILD_NATIVE_TESTS)
  enable_testing()
  function(add_unit_test name test)
    add_executable(${name} tests/native/${name}.cpp ${ARGN})
    target_include_directories(${name} PRIVATE src .deps/OpenXR-SDK/include)
    target_compile_definitions(${name} PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
    target_compile_options(${name} PRIVATE /W4 /EHsc)
    add_test(NAME ${test} COMMAND ${name})
  endfunction()
  add_unit_test(vr_frame_boundary_test vr_presentation_boundary)
  add_unit_test(research_patch_test research_patch_parser)
  add_unit_test(recenter_shortcut_test recenter_shortcut_binding)
  add_unit_test(hud_placement_test hud_placement_settings)
  add_unit_test(target_shape_test once_per_pair_target_shape)
  add_unit_test(screen_settings_test screen_placement_settings)
  add_unit_test(seat_menu_test seat_menu_channel)
  add_unit_test(xr_math_test xr_pose_projection_math)
  add_unit_test(eye_camera_test eye_camera_math)
  add_unit_test(stereo_scene_test stereo_scene_math)
  add_unit_test(eye_step_test eye_step_pairs)
  add_unit_test(wheel_surface_test paired_wheel_surface)
  add_unit_test(wheel_rule_test wheel_rule_instances)
  add_unit_test(vr_menu_test vr_menu_keys)
  add_unit_test(headset_resolution_test headset_resolution_crop)
  add_unit_test(gpu_usage_test gpu_usage_sampler src/gpu_usage.cpp)
  add_unit_test(cpu_usage_test cpu_usage_sampler src/cpu_usage.cpp)
  target_link_libraries(gpu_usage_test PRIVATE pdh.lib dxgi.lib)
  add_unit_test(vr_menu_panel_test vr_menu_panel_image src/vr_menu_panel.cpp src/screenshot.cpp)
  target_link_libraries(vr_menu_panel_test PRIVATE gdiplus.lib)
  add_unit_test(screenshot_test screenshot_format src/screenshot.cpp)
  add_unit_test(seat_panel_test seat_panel_image src/seat_panel.cpp)
  target_link_libraries(seat_panel_test PRIVATE d3d11.lib gdiplus.lib)
  add_unit_test(texture_presenter_test texture_presenter_state src/texture_presenter.cpp)
  target_link_libraries(texture_presenter_test PRIVATE d3d11.lib d3dcompiler.lib)
  add_unit_test(performance_display_test performance_display_strip src/performance_display.cpp)
  target_link_libraries(performance_display_test PRIVATE d3d11.lib)
  add_executable(performance_summary_test tests/native/performance_summary_test.cpp src/frame_timing.cpp src/gpu_usage.cpp)
  target_include_directories(performance_summary_test PRIVATE src)
  target_compile_definitions(performance_summary_test PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
  target_compile_options(performance_summary_test PRIVATE /W4 /EHsc)
  target_link_libraries(performance_summary_test PRIVATE pdh.lib)
  add_test(NAME performance_summary COMMAND performance_summary_test "${CMAKE_BINARY_DIR}/performance-summary-test")
  add_unit_test(d3d12_copy_test d3d12_queue_copy src/d3d12_copy.cpp)
  target_link_libraries(d3d12_copy_test PRIVATE d3d12.lib dxgi.lib dxguid.lib)
  add_unit_test(fsr_upscale_test fsr_upscale src/fsr_upscale.cpp src/d3d12_copy.cpp)
  target_include_directories(fsr_upscale_test PRIVATE "${FSR_SHADERS}" "${FSR_INCLUDE}")
  add_dependencies(fsr_upscale_test fsr_shaders)
  target_link_libraries(fsr_upscale_test PRIVATE d3d12.lib dxgi.lib dxguid.lib)
  add_unit_test(frame_reprojection_test frame_reprojection src/frame_reprojection.cpp src/d3d12_copy.cpp)
  target_include_directories(frame_reprojection_test PRIVATE "${REPROJECT_SHADERS}")
  add_dependencies(frame_reprojection_test reproject_shaders)
  target_link_libraries(frame_reprojection_test PRIVATE d3d12.lib dxgi.lib dxguid.lib)
  add_unit_test(rumble_test controller_rumble)
  add_unit_test(dlss_settings_test dlss_settings src/dlss_settings.cpp)
  add_unit_test(xr_runtime_test xr_frame_ownership src/xr_runtime.cpp)
  target_compile_definitions(xr_runtime_test PRIVATE XR_USE_PLATFORM_WIN32 XR_USE_GRAPHICS_API_D3D11 XR_USE_GRAPHICS_API_D3D12)
  target_link_libraries(xr_runtime_test PRIVATE d3d11.lib d3d12.lib dxgi.lib)
  add_proxy(proxy_fixture)
  set_target_properties(proxy_fixture PROPERTIES OUTPUT_NAME "F12020VR.TestProxy")
  target_compile_definitions(proxy_fixture PRIVATE F12020VR_TEST_FIXTURE=1)
  add_executable(proxy_test tests/native/proxy_test.cpp)
  set_target_properties(proxy_test PROPERTIES OUTPUT_NAME "F12020VR.NativeFixture")
  target_include_directories(proxy_test PRIVATE src "${CMAKE_BINARY_DIR}")
  target_compile_definitions(proxy_test PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
  target_compile_options(proxy_test PRIVATE /W4 /EHsc)
  target_link_libraries(proxy_test PRIVATE user32)
  add_test(NAME proxy_unsupported_passthrough COMMAND proxy_test "$<TARGET_FILE:d3d11>" unsupported)
  add_test(NAME proxy_fixture_observation COMMAND proxy_test "$<TARGET_FILE:proxy_fixture>" observe)
  add_test(NAME proxy_diagnostics_disabled COMMAND proxy_test "$<TARGET_FILE:proxy_fixture>" disabled)
  add_test(NAME runtime_probe_failure_json COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/native/runtime_probe_test.py" "$<TARGET_FILE:runtime_probe>")
  add_test(NAME export_generator COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/native/export_generator_test.py" "${CMAKE_SOURCE_DIR}/tools/generate_exports.py" "$ENV{WINDIR}/System32/d3d11.dll" "$ENV{WINDIR}/SysWOW64/d3d11.dll")
endif()
