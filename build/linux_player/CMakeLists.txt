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
add_custom_command(OUTPUT "${controller_source}"
    COMMAND "${Python3_EXECUTABLE}" "${startup_builder}" "${bunker_core}" "${CMAKE_CURRENT_BINARY_DIR}"
    DEPENDS "${startup_builder}" "${root}/build/native_player/bunker-1.17.3-startup.patch"
            "${root}/build/native_player/real-time-battle.patch" "${bunker_core}/controller_actions.c" VERBATIM)
add_custom_command(OUTPUT "${header_source}"
    COMMAND "${Python3_EXECUTABLE}" "${header_builder}" "${bunker_core}" "${header_source}"
    DEPENDS "${header_builder}" "${bunker_core}/bunker_button.c" "${bunker_core}/controller_actions.h" VERBATIM)
set(bunker_sources
    "${header_source}" "${bunker_core}/bunker_button_layout.c" "${bunker_core}/arena_season.c" "${bunker_core}/big_hunt_season.c"
    "${bunker_core}/controller_rules.c" "${controller_source}"
    "${bunker_core}/voice_language.c" "${bunker_core}/voice_language_step.c" "${bunker_core}/roulette_ads.c" "${bunker_core}/title_now.c"
    "${bunker_core}/free_cam.c" "${bunker_core}/free_cam_pose.c" "${bunker_core}/free_cam_ui.c")
set_source_files_properties(${bunker_sources} PROPERTIES COMPILE_OPTIONS "-std=gnu11")
add_library(GameAssembly SHARED api.S asset_bundles.cpp bunker_events.cpp engine_bridge.cpp firebase_linux.cpp display_settings.cpp supersample.cpp game_assembly.cpp game_pages.cpp game_traces.S header_button.cpp movie_player.cpp native_gc.cpp octo_download.cpp play_core.cpp restart_scene.cpp
    ${bunker_sources}
    "${root}/runtime/elfload.c" "${root}/runtime/runtime.cpp" "${root}/runtime/cooperative_poll.cpp"
    "${root}/runtime/format.cpp" "${root}/host/libc.cpp" "${root}/host/logging.cpp"
    "${root}/host/signal_host.cpp" "${root}/host/semaphore_host.cpp" "${root}/host/nonlocal_jmp.cpp"
    "${root}/host/signal_delivery.cpp" "${root}/runtime/signal_frame.cpp"
    "${root}/host/module_registry.cpp" "${root}/host/module_registry_elf.cpp" "${root}/host/firebase_app.cpp" ${objects})
target_sources(GameAssembly PRIVATE hdr_linux.cpp ../native_player/scene-shadows.cpp)
target_compile_features(GameAssembly PRIVATE cxx_std_17)
target_compile_options(GameAssembly PRIVATE -O2 -fvisibility=hidden)
target_compile_definitions(GameAssembly PRIVATE ADDRESS_SIZE_BITS=64)
target_include_directories(GameAssembly PRIVATE "${GENERATED}" "${root}/runtime" "${root}/host" "${root}/third_party/remill-include" "${bunker_core}")
# A verification build: the core writes what each press met to bunker-pad.log beside the player.
if(BUNKER_PAD_TRACE)
  target_compile_definitions(GameAssembly PRIVATE BUNKER_PAD_TRACE)
endif()
target_link_libraries(GameAssembly PRIVATE pthread dl atomic m OpenSSL::Crypto GL X11)
# The generated export list belongs to the game. Include the player's GLX
# entry points at link time, even when reusing previously translated objects.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${GENERATED}/exports.map")
file(READ "${GENERATED}/exports.map" game_exports)
if(NOT game_exports MATCHES "global:")
  message(FATAL_ERROR "Missing global symbols in the game export list")
endif()
foreach(entry glXSwapBuffers glXGetProcAddressARB)
  if(NOT game_exports MATCHES "${entry};")
    string(REPLACE "global:" "global: ${entry};" game_exports "${game_exports}")
  endif()
endforeach()
set(player_exports "${CMAKE_CURRENT_BINARY_DIR}/player-exports.map")
file(GENERATE OUTPUT "${player_exports}" CONTENT "${game_exports}")
target_link_options(GameAssembly PRIVATE -Wl,-z,defs -Wl,--wrap=sub_825aad50 -Wl,--wrap=sub_836175ec -Wl,--wrap=sub_853395b8 -Wl,--wrap=sub_85343504 -Wl,--wrap=sub_84bc1da8 -Wl,--wrap=sub_84bc1edc -Wl,--wrap=sub_84bc1efc "-Wl,--version-script=${player_exports}")
set_target_properties(GameAssembly PROPERTIES PREFIX "" LINK_DEPENDS "${player_exports}")
# The character spring animation group (build_spring_group.py): its object and
# the wraps that send the group's entries to it. Empty for a partial build.
file(READ "${GENERATED}/spring.rsp" spring)
if(spring)
  target_link_options(GameAssembly PRIVATE "@${GENERATED}/spring.rsp")
  set_property(TARGET GameAssembly APPEND PROPERTY LINK_DEPENDS "${GENERATED}/spring.rsp")
endif()
