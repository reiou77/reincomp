#!/bin/sh
# The Linux player's controller, component-list and bridge tests, on Linux:
#   build/linux_player/tests/run.sh BUNKER
# BUNKER is the pinned Bunker checkout (its controller_rules.c is part of the player).
set -eu
here=$(cd "$(dirname "$0")" && pwd)
core=${1:?usage: run.sh BUNKER}/android/app/src/main/cpp
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
python3 -B "$here/test_archive_movie.py"
python3 -B "$here/test_controller_pacing.py" "$1"
g++ -std=c++17 -O2 "$here/../../native_player/tests/mod-story.cpp" -o "$out/mod-story"
"$out/mod-story"
gcc -std=gnu11 -Wall -Wextra -c "$core/controller_rules.c" -o "$out/rules.o"
g++ -std=c++17 -Wall -Wextra -I"$core" "$here/test_play_controller.cpp" "$out/rules.o" -o "$out/test" -lm
"$out/test"
for region in -UREINCOMP_JP -DREINCOMP_JP; do
    g++ -std=c++17 -O2 -w -pthread "$region" -DADDRESS_SIZE_BITS=64 -I"$here/../../../third_party/remill-include" \
        -I"$here/../../../runtime" -I"$here/../../../host" -I"$core" \
        "$here/../../../recompiler/tests/linux-input.cpp" "$out/rules.o" -o "$out/input"
    "$out/input"
done
g++ -std=c++17 -Wall -Wextra "$here/test_component_list.cpp" -o "$out/component_list"
"$out/component_list"
g++ -std=c++17 -Wall -Wextra -pthread "$here/test_write_barrier.cpp" -o "$out/write_barrier"
"$out/write_barrier"
g++ -std=c++17 -Wall -Wextra -pthread "$here/test_engine_slot.cpp" -o "$out/engine_slot"
"$out/engine_slot"
g++ -std=c++17 -Wall -Wextra "$here/test_metadata_leaves.cpp" -o "$out/metadata_leaves"
"$out/metadata_leaves"
g++ -std=c++17 -O2 -w -DADDRESS_SIZE_BITS=64 -I"$here/../../../third_party/remill-include" "$here/test_ui_vertex.cpp" -o "$out/ui_vertex"
"$out/ui_vertex" && echo "PASS ui vertex: AddVert and AddQuad append as Unity UI does, falling back otherwise"
for region in -UREINCOMP_JP -DREINCOMP_JP; do
    g++ -std=c++17 -O2 -w "$region" -DADDRESS_SIZE_BITS=64 -I"$here/../../../third_party/remill-include" "$here/test_frame_rate.cpp" -o "$out/frame_rate"
    "$out/frame_rate"
done
g++ -std=c++17 -O2 -Wall -Wextra "$here/test_load_gc.cpp" -o "$out/load_gc"
REINCOMP_DECK=0 "$out/load_gc"
REINCOMP_DECK=1 "$out/load_gc"
g++ -std=c++17 -Wall -Wextra "$here/test_standard_streams.cpp" -o "$out/standard_streams"
"$out/standard_streams"
# Display's Supersampling: its rules, and the player builds it in and wraps the engine's calls with it.
g++ -std=c++17 -Wall -Wextra "$here/test_supersample.cpp" -o "$out/supersample"
"$out/supersample"
grep -q 'supersample\.cpp' "$here/../CMakeLists.txt" && grep -q 'wrapLinuxDisplay(name,' "$here/../engine_bridge.cpp" &&
    grep -q 'wrapLinuxSupersample(name,' "$here/../upscaler.cpp" &&
    grep -q 'setLinuxSupersample(next.supersample)' "$here/../display_settings.cpp" ||
    { echo "FAIL the player does not build in or call supersampling"; exit 1; }
g++ -std=c++17 -O2 -w -DADDRESS_SIZE_BITS=64 -I"$here/../../../third_party/remill-include" -I"$here/../../../runtime" -I"$core" \
    "$here/test_bunker_events.cpp" "$here/../bunker_events.cpp" -o "$out/bunker_events"
"$out/bunker_events" 2>/dev/null
# Issue 22: a change in Pod Programs returns the game to its title (Bunker's title_now.c, built into the player).
gcc -std=gnu11 -Wall -Wextra -c "$core/title_now.c" -o "$out/title_now.o"
g++ -std=c++17 -Wall -Wextra -I"$core" "$here/test_title_now.cpp" "$out/title_now.o" -o "$out/title_now"
"$out/title_now" 2>/dev/null
grep -q 'title_now\.c' "$here/../CMakeLists.txt" && grep -q 'linuxTitleFrame(resolve,say)' "$here/../play_core.cpp" ||
    { echo "FAIL the player does not build in or call title_now"; exit 1; }
# Issue 23: the return to the title unloads the transition scene (restart_scene.cpp, wrapped at link).
g++ -std=c++17 -O2 -w -DADDRESS_SIZE_BITS=64 -I"$here/../../../third_party/remill-include" -I"$here/../../../runtime"     "$here/test_restart_scene.cpp" "$here/../restart_scene.cpp" -o "$out/restart_scene"
"$out/restart_scene" 2>/dev/null
grep -q 'restart_scene\.cpp' "$here/../CMakeLists.txt" && grep -q 'foreach(entry .*836175ec' "$here/../CMakeLists.txt" &&
    grep -Fq -- '--wrap=sub_${entry}' "$here/../CMakeLists.txt" ||
    { echo "FAIL the player does not build or link restart_scene.cpp's wrap"; exit 1; }
# Bunker's game-code fixes in the library the lift reads (needs the Global libil2cpp.so).
if [ -n "${REINCOMP_TEST_IL2CPP:-}" ]; then
    REINCOMP_TEST_BUNKER=$1 python3 "$here/test_bunker_library_patches.py"
fi
# The desktop scheduler, arena, scene, camera and HUD have changes on top
# of Bunker 2.5.0. Flag upstream drift in those files too, so a new pin
# cannot silently drop a mobile fix when desktop headers are refreshed.
if [ -f "$core/real_time_battle.h" ]; then
    for header in "$here"/../../../host/real_time_*.h; do
        upstream="$core/${header##*/}"
        if cmp -s "$header" "$upstream"; then continue; fi
        case "${header##*/}" in
            real_time_arena.h)  base=8be3e1feb40f012ffa574a83e292789afcaa1bb879fe75284ed53e7b4f26b6c7 ;;
            real_time_battle.h) base=4f3b756994440af5ceaf3979f9d7739a6233a5211819de4c1b8f8d14af33ee12 ;;
            real_time_camera.h) base=35b2d431c45b33418482b1a5f3660d7c709b56921ed7a50e2f76bc090671d12b ;;
            real_time_controls.h) base=efe11252395e3d55ab1cda477ad8df19c1393752d11083febdecf987fec8c0bb ;;
            real_time_scene.h)  base=4466af7287d846fa8c818eeae47155d66fdc4d5d7d09c95abbca836b682a0edf ;;
            real_time_view.h)   base=9cb6a8f6543ec7889deff44abadfb66b10cc875bcc801a4bfc8b92b238b52eb4 ;;
            *) cmp "$header" "$upstream"; continue ;;
        esac
        printf '%s  %s\n' "$base" "$upstream" | sha256sum -c -
    done
fi
# Battle scheduler and device handoffs are shared by Windows and Linux.
g++ -std=c++17 -O2 -Wall -Wextra "$here/../../native_player/tests/real-time-battle.cpp" -o "$out/real_time"
"$out/real_time"
# The native controller every player shares, its game side, and the phones' bridge against Bunker's core.
g++ -std=c++17 -O2 -Wall -Wextra "$here/../../native_player/tests/pad-native.cpp" -o "$out/pad_native"
"$out/pad_native"
g++ -std=c++17 -O2 -Wall -Wextra -pthread "$here/../../native_player/tests/pad-native-game.cpp" -o "$out/pad_native_game"
"$out/pad_native_game"
g++ -std=c++17 -O2 -Wall -Wextra -pthread -I"$core" "$here/../../native_player/tests/mobile-pad.cpp" -o "$out/mobile_pad"
"$out/mobile_pad"
# The free camera: the controls both desktop players share, and Bunker's camera code is built in and called.
g++ -std=c++17 -Wall -Wextra "$here/../../native_player/tests/free-cam-controls.cpp" -o "$out/free_cam_controls"
"$out/free_cam_controls"
python3 "$here/../../native_player/mod_player.py" "$core" "$out"
gcc -std=gnu11 -Wall -Wextra -Werror -I"$core" -fsyntax-only "$out/free_cam.c" "$out/free_cam_ui.c" "$out/free_cam_pose.c" "$out/controller_actions.c" "$out/battle_mods.c" "$out/battle_mods_ui.c"
gcc -std=gnu11 -Wall -Wextra -Werror -I"$core" "$here/../../native_player/tests/external-follow.c" -lm -o "$out/external_follow"
"$out/external_follow"
# The staged camera links the same WASM interpreter as the game.
field_lib=${REINCOMP_FIELD_LIBRARY:-}
if [ -z "$field_lib" ]; then
    cargo build --locked --release --manifest-path "$here/../../../host/field_vm/Cargo.toml" --target-dir "$out/field-vm"
    field_lib="$out/field-vm/release/libreincomp_field.a"
fi
gcc -std=gnu11 -Wall -Wextra -Werror -ffunction-sections -fdata-sections -I"$out" -I"$core" \
    "$here/../../native_player/tests/external-player.c" "$out/battle_mods.c" "$core/battle_mods_settings.c" \
    "$out/free_cam.c" "$out/free_cam_pose.c" "$out/free_cam_ui.c" "$field_lib" -Wl,--gc-sections -pthread -ldl -lm -o "$out/external_player"
(cd "$out" && ./external_player)
gcc -std=gnu11 -Wall -Wextra -Werror -fsyntax-only "$core/free_cam.c" "$core/free_cam_pose.c" "$core/free_cam_ui.c"
grep -q 'free_cam_ui\.c' "$here/../CMakeLists.txt" && grep -q 'freeCamFrame();' "$here/../play_core.cpp" &&
    grep -Fq 'method==linuxFreeCamLateUpdate() ? linuxFreeCamLate : linux_header::after(method)' "$here/../game_assembly.cpp" &&
    grep -Fq 'if (!exception || !*exception) after(reinterpret_cast<void *>(args[1]));' "$here/../game_assembly.cpp" &&
    grep -q 'fly(!inactive' "$here/../desktop_input.h" ||
    { echo "FAIL the player does not build in or call the free camera"; exit 1; }
