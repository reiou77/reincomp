# Real-time battles

The experimental mode is part of the regular player. Open **Bunker → Pod Programs → Mods → Battle**, check **Real-time battles** and save. To return to turn-based play, clear the box and save. A new wave reads the setting when it starts, so changing it during an attack lets the wave finish under the same rules.

The setting is off by default and independent of gameplay presets. It applies to normal main, sub, event, extra and side-story quest encounters. Tutorials, Arena PvP, Big Hunt and auto-repeat use their original battle rules.

## Controls

| Action | Keyboard | Xbox / PlayStation |
| --- | --- | --- |
| Move | WASD | Left stick |
| Attack once or keep attacking | Tap or hold J | X / Square |
| Dodge | K | B / Circle |
| Next enemy | T | Click right stick |
| Previous or next party member | Q / E | LB / RB or L1 / R1 |
| First weapon skill | 1 | D-pad left |
| Second weapon skill | 2 | Y / Triangle |

The **YOU** tag, solid diamond and outlined portrait follow your character. The open diamond marks your **TARGET**. A defeated target is replaced automatically. Switches follow the order of the portraits and skip defeated allies. Your companions fight independently.

The top strip shows attack and dodge availability. Tap attack to buffer one request during recovery. Switching characters or dodging clears a buffered attack. The skills on the party bar are still usable.

Watch for **DODGE** above your character. Dodge while steering to dash, or release the stick to step back. A dodge can protect a character during an attack even when its animation prevents movement. **EVADED** means a hit was avoided. A warning can also precede an attack on a teammate.

On Bunker for Android and iOS, drag on the left to steer. Tap or hold **Attack** on the right. Use **Dodge**, **Target** and **Switch** above the party bar.

## Implementation

[The scheduler](../host/real_time_battle.h) uses the battle clock and each fighter’s agility. Up to three actions can play together. The game shares target data during skill preparation, so only one action enters preparation at a time. Enemies and allies still use their own skills, animations and damage calculations. The server handles results and rewards.

[The desktop adapter](../build/native_player/real-time-battle.h) resolves guest addresses for Global and Japanese 3.7.1 through [the selected profile](../game/guest.h). It checks the saved switch and encounter type before taking over the order queue. The [Unity HUD](../host/real_time_view.h) follows the actors and uses the wave counter’s font. The [arena adapter](../host/real_time_arena.h) releases the original movement lane on supported fields and retains floor and wall checks. The [camera](../host/real_time_camera.h) frames both subjects unless the free camera is active.

The scheduler, input state and scene code are shared with Bunker. The desktop build includes a copy for players targeting the pinned Bunker release. When updating the pin, keep the `host/real_time_*.h` headers in sync with `android/app/src/main/cpp` in Bunker. The Linux suite checks for differences when the checkout includes these headers. The packaging step stages the [Mods page and controller selection](../build/native_player/real-time-battle.patch) only when the pinned checkout lacks them. A fresh player build includes both combat modes.

## Verification

Run `build/linux_player/tests/run.sh /path/to/bunker` on Linux. On Windows, build `build/native_player/tests/real-time-battle.cpp` and `build/native_player/tests/desktop-input.cpp` with the same C++17 compiler used for the player. The latter links against `dinput8`, `dxguid` and `hid`.

For an in-game check, start an ordinary multi-wave quest with three party members. Move toward an arena edge, hold attack, change target and switch twice. Dodge on a warning and pause. Resume, save the opposite mode in Mods, and check the controls and camera in the next wave. Verify that the quest completes, rewards are recorded once and the save can be reopened.
