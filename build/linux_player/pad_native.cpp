// The native controller's game side on Linux: the Windows player's focus, movement and skip code
// (desktop-focus.h, desktop-move.h, desktop-skip.h), given the IL2CPP API through linuxBunkerResolve.
// play_controller.h calls it from Unity's main thread, as desktop-input.h does on Windows.
#define REINCOMP_PAD_AUTOMATION
#include "../native_player/pad-native-game.h"
#include "../../host/pad_layout.h"
#include "automation_pointer.h"

void *linuxBunkerResolve(const char *name);

const pad_native::Game *linuxPadNative() {
    pad_native_game::start(linuxBunkerResolve);
    reincomp::game::fieldCovered=pad_native_game::desktop_focus::fieldPaused;
    return &pad_native_game::game();
}
void linuxPadNativeSettings(const char *text) { pad_native_game::configure(text ? text : ""); }
void linuxPadBackground(bool on) { pad_native_game::runInBackground(on); }

// Test only (REINCOMP_AUTOMATION): the automation hook, as the Windows player's frame hook runs it.
// Its touches and keys go to the input as mouse and key steps (automation_pointer.h).
// Unity's main thread, once a frame (play_core.cpp's linuxPadFrame).
void linuxAutomationFrame() {
    static const bool wanted=[] {
        const char *file=std::getenv("REINCOMP_AUTOMATION");
        if (!file || !*file) return false;
        pad_native_game::start(linuxBunkerResolve);
        auto &touches=pad_native_game::desktop_automation::touches();
        touches.edge=automation_pointer::edge; touches.drag=automation_pointer::drag;
        touches.wheel=automation_pointer::wheel; touches.key=automation_pointer::key;
        return true;
    }();
    if (wanted) pad_native_game::desktop_automation::tick();
}
