// The native controller's game side on Linux: the Windows player's focus, movement and skip code
// (desktop-focus.h, desktop-move.h, desktop-skip.h), given the IL2CPP API through linuxBunkerResolve.
// play_controller.h calls it from Unity's main thread, as desktop-input.h does on Windows.
#include "../native_player/pad-native-game.h"

void *linuxBunkerResolve(const char *name);

const pad_native::Game *linuxPadNative() {
    pad_native_game::start(linuxBunkerResolve);
    return &pad_native_game::game();
}
void linuxPadNativeSettings(const char *text) { pad_native_game::configure(text ? text : ""); }
void linuxPadBackground(bool on) { pad_native_game::runInBackground(on); }
