# Real-time battles

The experimental mode is part of the regular player. Open **Bunker → Pod Programs → Mods → Battle**, check **Real-time battles** and save. To return to turn-based play, clear the box and save. A new wave reads the setting when it starts, so changing it during an attack lets the wave finish under the same rules.

The setting is off by default and independent of gameplay presets. It applies to normal main, sub, event, extra and side-story quest encounters. Tutorials, Arena PvP, Big Hunt and auto-repeat use their original battle rules.

## Controls

| Action | Mouse and keyboard | Xbox / PlayStation |
| --- | --- | --- |
| Move | WASD | Left stick |
| Attack once or keep attacking | Left-click or J, tap or hold | X / Square |
| Dodge | Right-click or K | B / Circle |
| Next enemy | T | Click right stick |
| Previous or next party member | Q / E | LB / RB or L1 / R1 |
| First weapon skill | 1 | D-pad left |
| Second weapon skill | 2 | Y / Triangle |
| Character skill (ultimate) | 3 | RT / R2 |
| Companion skills | 4 | LT / L2 |

The **YOU** tag, solid diamond and outlined portrait follow your character. The open diamond marks your **TARGET**. A defeated target is replaced automatically. Switches follow the order of the portraits and skip defeated allies. Your companions fight independently.

Left-click in the open arena to attack the selected enemy. The party bar, left-hand enemy panels and top controls still take ordinary clicks. A drag stays with the action or panel where it began.

Tap attack for a quick opener. Hold to chain into longer follow-ups when the fighter has them. Releasing lets the current move finish and resets the next press to the opener. During recovery you can queue one tap. Switching characters or dodging clears the queue. While an enemy special blocks a basic attack, you can still steer, dodge or choose another target.

**INCOMING** warns that an enemy is preparing to strike. Wait for **DODGE** during the swing and dodge just before contact. Steer to dash or stop steering to step back. You can evade during your own attack even if its animation prevents movement. **EVADED** confirms a miss. A warning can also precede an attack on a teammate.

Your two weapon skills sweep the camera in opposite directions. The ultimate starts with a closer, lower shot and pulls back to show the impact. The camera eases out for incoming hits and dodges. Switching characters or ending the skill returns you to the arena view. Free camera keeps priority.

On Bunker for Android and iOS, drag on the left to steer. Tap or hold **Attack** on the right. Use **Dodge**, **Target** and **Switch** above the party bar.

## Implementation

[The scheduler](../host/real_time_battle.h) uses the battle clock and each fighter’s agility. At normal speed a dodge protects you for 0.7 seconds and recharges in 1.2 seconds. Enemy attacks against the controlled fighter use the animation's impact event to resolve each hit. Up to three actions can play together. The game shares target data during skill preparation, so only one action enters preparation at a time.

The controlled fighter's basic attacks use the game's own moves in order of hit count. The first press starts immediately, then a sustained hold selects the second and third options when available. Playback speed scales with clip length, up to 2.85×. Weapon skills, ultimates and enemy attacks keep their usual speed. At wave clear the camera blends back to the game's view while the party regroups.

[The desktop adapter](../build/native_player/real-time-battle.h) resolves guest addresses for Global and Japanese 3.7.1 through [the selected profile](../game/guest.h). It checks the saved switch and encounter type before taking over the order queue. The [Unity HUD](../host/real_time_view.h) follows the actors and uses the wave counter’s font. The [arena adapter](../host/real_time_arena.h) releases the original movement lane on supported fields and retains floor and wall checks. The [camera](../host/real_time_camera.h) frames both subjects unless the free camera is active.

The desktop build includes Bunker's shared battle headers with desktop changes to the scheduler, arena, scene, HUD and camera. When updating the pin, compare `host/real_time_*.h` with `android/app/src/main/cpp` in Bunker. The Linux suite checks the upstream versions of the files with desktop changes and compares the remaining headers directly. The packaging step stages the [Mods page and controller selection](../build/native_player/real-time-battle.patch) only when the pinned checkout lacks them. A fresh player build includes both combat modes.

## Verification

Run `build/linux_player/tests/run.sh /path/to/bunker` on Linux. On Windows, build `build/native_player/tests/real-time-battle.cpp` and `build/native_player/tests/desktop-input.cpp` with the same C++17 compiler used for the player. The latter links against `dinput8`, `dxguid` and `hid`.

For an in-game check, start an ordinary multi-wave quest with three party members. Move toward an arena edge, hold left-click, change target and switch twice. Right-click on **DODGE**. Trigger each skill from the party bar and again with 1, 2 and 3. Check that shots begin on playback, clear obstacles and ease back after a cast or switch. Pause, resume, save the opposite mode in Mods, and check the controls and camera in the next wave. Verify that the quest completes, rewards are recorded once and the save can be reopened.
