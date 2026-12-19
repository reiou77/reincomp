cmake_minimum_required(VERSION 3.18)
project(LinuxGameAssembly LANGUAGES C CXX ASM)
find_package(OpenSSL REQUIRED COMPONENTS Crypto)
find_package(Python3 REQUIRED COMPONENTS Interpreter)
set(root "${CMAKE_CURRENT_SOURCE_DIR}/../..")
file(STRINGS "${GENERATED}/objects.txt" objects)
# Native modules from the pinned Bunker checkout (-DBUNKER=<folder>).
if(NOT BUNKER)
  message(FATAL_ERROR "Set BUNKER to the pinned Bunker checkout.")
endif()
set(bunker_core "${BUNKER}/android/app/src/main/cpp")
set(header_builder "${root}/build/native_player/header_button.py")
set(header_source "${CMAKE_CURRENT_BINARY_DIR}/bunker_button.c")
set(startup_builder "${root}/build/native_player/startup_backport.py")
set(controller_source "${CMAKE_CURRENT_BINARY_DIR}/controller_actions.c")
set(mod_src "${root}/build/native_player")
set(mod_driver_sources "${controller_source}" "${CMAKE_CURRENT_BINARY_DIR}/free_cam.c"
    "${CMAKE_CURRENT_BINARY_DIR}/free_cam_ui.c" "${CMAKE_CURRENT_BINARY_DIR}/free_cam_pose.c"
    "${CMAKE_CURRENT_BINARY_DIR}/battle_mods.c" "${CMAKE_CURRENT_BINARY_DIR}/battle_mods_ui.c")
add_custom_command(OUTPUT ${mod_driver_sources}
    BYPRODUCTS "${CMAKE_CURRENT_BINARY_DIR}/external-player.h" "${CMAKE_CURRENT_BINARY_DIR}/external-follow.h"
        "${CMAKE_CURRENT_BINARY_DIR}/external-follow.inc" "${CMAKE_CURRENT_BINARY_DIR}/external-inertia.h"
        "${CMAKE_CURRENT_BINARY_DIR}/external-program.h"
    COMMAND "${Python3_EXECUTABLE}" "${mod_src}/mod_player.py" "${bunker_core}" "${CMAKE_CURRENT_BINARY_DIR}"
    DEPENDS "${startup_builder}" "${header_builder}" "${mod_src}/bunker-1.17.3-startup.patch"
            "${mod_src}/real-time-battle.patch" "${mod_src}/controller-pacing.patch"
            "${mod_src}/mod_player.py" "${mod_src}/external-player.patch"
            "${mod_src}/external-player.h" "${mod_src}/external-follow.h" "${mod_src}/external-follow.inc"
            "${mod_src}/external-stick.patch" "${mod_src}/external-inertia.h" "${mod_src}/external-program.h"
            "${bunker_core}/controller_actions.c" "${bunker_core}/free_cam.c" "${bunker_core}/battle_mods.c"
            "${bunker_core}/free_cam_ui.c" "${bunker_core}/free_cam_pose.c" "${bunker_core}/free_cam_pose.h" "${bunker_core}/free_cam.h"
            "${bunker_core}/battle_mods_ui.c" VERBATIM)
add_custom_command(OUTPUT "${header_source}"
    COMMAND "${Python3_EXECUTABLE}" "${header_builder}" "${bunker_core}" "${header_source}"
    DEPENDS "${header_builder}" "${bunker_core}/bunker_button.c" "${bunker_core}/controller_actions.h" VERBATIM)
set(bunker_sources
    "${header_source}" "${bunker_core}/bunker_button_layout.c" "${bunker_core}/arena_season.c" "${bunker_core}/big_hunt_season.c"
    "${bunker_core}/controller_rules.c" ${mod_driver_sources} "${bunker_core}/battle_mods_settings.c"
    "${bunker_core}/voice_language.c" "${bunker_core}/voice_language_step.c" "${bunker_core}/roulette_ads.c" "${bunker_core}/title_now.c")
set_source_files_properties(${bunker_sources} PROPERTIES COMPILE_OPTIONS "-std=gnu11")
add_library(GameAssembly SHARED api.S asset_bundles.cpp bunker_events.cpp engine_bridge.cpp firebase_linux.cpp display_settings.cpp supersample.cpp game_assembly.cpp game_pages.cpp game_traces.S header_button.cpp movie_player.cpp native_gc.cpp octo_download.cpp pad_native.cpp play_core.cpp restart_scene.cpp
    ${bunker_sources}
    "${root}/runtime/elfload.c" "${root}/runtime/runtime.cpp" "${root}/runtime/cooperative_poll.cpp"
    "${root}/runtime/format.cpp" "${root}/host/libc.cpp" "${root}/host/logging.cpp"
    "${root}/host/signal_host.cpp" "${root}/host/semaphore_host.cpp" "${root}/host/nonlocal_jmp.cpp"
    "${root}/host/signal_delivery.cpp" "${root}/runtime/signal_frame.cpp"
    "${root}/host/module_registry.cpp" "${root}/host/module_registry_elf.cpp" "${root}/host/firebase_app.cpp" ${objects})
target_sources(GameAssembly PRIVATE hdr_linux.cpp upscaler.cpp ../native_player/scene-shadows.cpp)
target_compile_features(GameAssembly PRIVATE cxx_std_17)
target_compile_options(GameAssembly PRIVATE -O2 -fvisibility=hidden)
target_compile_definitions(GameAssembly PRIVATE ADDRESS_SIZE_BITS=64)
target_include_directories(GameAssembly PRIVATE "${GENERATED}" "${root}/runtime" "${root}/host" "${root}/third_party/remill-include" "${CMAKE_CURRENT_BINARY_DIR}" "${bunker_core}")
# A verification build: the core writes what each press met to bunker-pad.log beside the player.
if(BUNKER_PAD_TRACE)
  target_compile_definitions(GameAssembly PRIVATE BUNKER_PAD_TRACE)
endif()
set(vm_src "${root}/host/field_vm")
set(vm_dest "${CMAKE_CURRENT_BINARY_DIR}/field-vm")
set(vm_library "${vm_dest}/x86_64-unknown-linux-gnu/release/libreincomp_field.a")
add_custom_command(OUTPUT "${vm_library}"
    COMMAND cargo build --locked --release --target x86_64-unknown-linux-gnu
            --manifest-path "${vm_src}/Cargo.toml" --target-dir "${vm_dest}"
    DEPENDS "${vm_src}/Cargo.toml" "${vm_src}/Cargo.lock" "${vm_src}/src/lib.rs" VERBATIM)
add_custom_target(field_vm DEPENDS "${vm_library}")
add_dependencies(GameAssembly field_vm)
target_link_libraries(GameAssembly PRIVATE "${vm_library}" pthread dl atomic m OpenSSL::Crypto GL X11)
# The generated export list belongs to the game. Include the player's GLX
# entry points at link time, even when reusing previously translated objects.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${GENERATED}/exports.map")
file(READ "${GENERATED}/exports.map" game_exports)
if(NOT game_exports MATCHES "global:")
  message(FATAL_ERROR "Missing global symbols in the game export list")
endif()
foreach(entry glXSwapBuffers glXGetProcAddressARB ReincompRegisterSceneV1 ReincompFieldsV1)
  if(NOT game_exports MATCHES "${entry};")
    string(REPLACE "global:" "global: ${entry};" game_exports "${game_exports}")
  endif()
endforeach()
set(player_exports "${CMAKE_CURRENT_BINARY_DIR}/player-exports.map")
file(GENERATE OUTPUT "${player_exports}" CONTENT "${game_exports}")
target_link_options(GameAssembly PRIVATE -Wl,-z,defs "-Wl,--version-script=${player_exports}")
set(game_region global)
if(EXISTS "${GENERATED}/game-region.txt")
  file(STRINGS "${GENERATED}/game-region.txt" game_region LIMIT_COUNT 1)
endif()
if(game_region STREQUAL "jp")
  target_compile_definitions(GameAssembly PRIVATE REINCOMP_JP BUNKER_GAME_REGION)
elseif(NOT game_region STREQUAL "global")
  message(FATAL_ERROR "Unknown game region: ${game_region}")
endif()
foreach(entry 825aad50 836175ec 853395b8 85343504 84bc1da8 84bc1edc 84bc1efc)
  if(game_region STREQUAL "jp")
    file(STRINGS "${root}/game/jp/addresses.h" line REGEX "^#define REINCOMP_JP_${entry} [0-9a-f]+$")
    if(NOT line)
      message(FATAL_ERROR "Missing JP address for ${entry}")
    endif()
    string(REGEX REPLACE ".* " "" entry "${line}")
  endif()
  target_link_options(GameAssembly PRIVATE "-Wl,--wrap=sub_${entry}")
endforeach()
set_target_properties(GameAssembly PROPERTIES PREFIX "" LINK_DEPENDS "${player_exports}")
# The character spring animation group (build_spring_group.py): its object and
# the wraps that send the group's entries to it. Empty for a partial build.
file(READ "${GENERATED}/spring.rsp" spring)
if(spring)
  target_link_options(GameAssembly PRIVATE "@${GENERATED}/spring.rsp")
  set_property(TARGET GameAssembly APPEND PROPERTY LINK_DEPENDS "${GENERATED}/spring.rsp")
endif()
