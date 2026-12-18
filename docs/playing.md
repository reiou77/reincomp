# Playing on desktop

[Setup](setup.md) · [Controls](#controls) · [Display](#display) · [Saves](#saves) · [Known issues](#known-issues)

Bunker 2.0 opens the new overview by default, even before you sign in.
Press **Esc** to close a preview or go back one step. For the original
layout, turn off **Options → Use new design**. To switch back, choose
**⋮ → Use new design**. The launcher remembers your choice.

## Spending monthly Mama Medals

Open **Bunker → Pod Programs → Content** to choose when the shops appear.
The same exchange rules apply on Windows, Linux and the
[integrated Android and iOS builds](portable-mods.md#building-the-mobile-players).

- **Everything open** is the default for fresh builds. It keeps all 18 exchanges
  available together, from July 2021 through December 2022. On an existing
  installation, select **Everything open → Apply everything** and confirm once
  to refresh the shops, bonus quests and tickets.
- **Original calendar** opens each exchange when its medal becomes valid and
  closes it when the medal expires. Two months can overlap. Global starts
  with August 2021 medals and the Japanese edition starts with July 2021.
- **Custom banners** keeps the monthly shops independent of the summon and
  Record shop switches. Content preserves hand-edited shop and expiry lists.

In the game's **Exchange** menu, match the month on your medals to the shop.
Global calls the August 2022 shop **JPN 1.5-Year Anniv. Mama Medals**.
Mama Points still have their own exchange.

See [what Everything open includes](builder-content.md) for details about
summons, exchanges and rewards.

## Hard enemies in Subjugation

Open **Bunker → Pod Programs → Mods → Challenges**, choose a **Hard enemies**
multiplier, turn on **Include Subjugation bosses** and save. The switch is
off by default. You can turn it off again without changing the difficulty
of other quests.

Subjugation rewards still depend on your score. This option adds no extra
reward multiplier. Main-story fights with a fixed party keep their original
difficulty. If you switch off Hard enemies, the game remembers your
Subjugation preference for the next time you turn it on.

## Playing an external story

Enable a story in **Bunker → Pod Programs → External Mods** and apply your changes.
Restart the game for native plugins, battle controls or camera changes.
The manager shows each story’s location. Once in the Cage, open Mama’s menu.

- **Quests → Subquests** lists external stories and quest chapters. If multiple stories share the same entry, open **Side Stories** and choose a title.
- **Menu** lists packs that use the main menu. Look under **More** for additional entries.
- In a walking scene, tap a marker or use the movement and interaction controls. Choose **Exit** to leave.

See [External Mods](external-mods.md) for setup and authoring instructions.

## Startup and interface

In **Bunker → Pod Programs → Mods → Startup**, turn on **Skip splash screens and startup videos** and select **Save**.
The next launch skips the opening notice, logos, sound reminder and automatic login movies.
You still get **Tap to Start**, and you can watch story movies and title-screen replays as usual.
The option is off by default. Uncheck it and save to restore the intro.

The same section has a separate **Skip Mama’s daily news** switch. You still see login bonuses and introductions to new features.
Under **Mods → Interface**, you can hide the mission and gift counts or Mama’s roulette button.
Rewards still need to be claimed in Missions and Gift Box, and gifts can expire. Save and restart to apply these changes.

## Real-time battles

On Windows and Linux, open **Bunker → Pod Programs → Mods → Battle**.
Check **Real-time battles** and save. Uncheck it and save to restore turn-based
combat. The switch is off by default. A change takes effect at the next wave.

Move with **WASD**. **Left-click** in the arena or press **J** to attack.
Hold either to keep attacking. **Right-click** or press **K** when **DODGE**
appears. Use **T** to cycle targets and **Q/E** to switch characters.
**1** and **2** use your side skills. **3** uses your character's ultimate.
Each of these skills has its own camera move.

See [Real-time battles](real-time-combat.md) for controller bindings and
supported quests. The controls below describe the standard battle system.

## Controls

Open **Bunker → Pod Programs → Controller** in the new interface. Choose **Field**, **Menus**, **Battle**, **Real-time** or **Camera**, then select the key or button next to an action. Press the new input or pick it on screen. If another action on that tab already uses it, you can swap the two.

**Test inputs** checks your draft. **Save changes** applies it when you return to play. **Discard** undoes unsaved edits, and **Reset this tab** restores one set of defaults. When configuring another device, select its platform first. Windows, Linux, Android and iOS each keep their own settings.

Xbox and PlayStation show different names for the same controller buttons. **Basics** lists fixed controls, including the shortcut to open Bunker. Touch and mouse gestures stay available. The illustrated guide and the list below show the defaults.

### Default controls

- Mouse or touch: tap and drag.
- Move with WASD, the arrow keys, the left stick or the D-pad. Hold Left Shift to walk, or toggle walking with Tab or a left-stick click (L3). A gentle stick tilt also gives you fine movement.
- Press R, Xbox X or PlayStation Square to toggle field auto-run when the Auto button is available.
- Aim with the right stick or swipe the DualSense touchpad with one finger. By default the controller ring fades after one second and hides as soon as you use the mouse.
- Press A, Cross or the DualSense touchpad to tap at the controller ring’s position. Esc, Mouse Back, B or Circle goes back. Space, Y or Triangle skips.
- On Windows and Linux, the controller also acts straight on the screen the game shows, and each of these has a key. Bunker → Pod Programs → Controller shows them with pictures and holds the settings.
  - Field: Menu (PlayStation Create) or M opens and closes the game’s menu. Once the ring has been still for a second, A or Enter uses the mark over something to examine, enter or talk to, and answers Yes where the game asks.
  - Dialogs: with the ring still, A or Enter presses OK (or Close when that is the only button). B or Esc cancels or closes; with an item’s pop-up open, B or Esc closes only the pop-up.
  - Menus: LB and RB (L1, R1) or Q and E move to the previous or next tab of the menu bar, and Menu or M opens Menu. The left stick and the D-pad scroll the list under the ring, up and down or sideways as the list runs; the mouse wheel and Page Up and Page Down scroll the list under the pointer, a sideways one too.
  - Battle: LB and RB or Q and E choose a character, and the ring rests on the chosen one. X and Y (Square, Triangle) or 1 and 2 use that character’s weapon skills, RT (R2) or 3 the character skill, LT (L2) or 4 opens the companion skills. D-pad up or F switches Auto, D-pad right or G double speed, the right-stick click (R3) or T aims at the next enemy in the order of their panels from the top (after the last, the first again), and Menu or M opens the battle menu.
  - When several controllers are connected, move a stick or press a button on the one you want to use. On Linux, let the sticks return to centre after connecting a controller. The game and Bunker check the device's axes and buttons and ignore motion sensors.
  - To play with the keyboard and mouse only, open **Bunker → Pod Programs → Controller → Settings**, turn **Gamepad input** off and save. This setting defaults to **On** and takes priority over **Background gamepad input**. **Test inputs** shows stick positions when the browser provides standard gamepad axes.
  - On Linux the Bunker window draws the ring. Mouse Back and the DualSense touchpad are available on Windows.
- **Free camera.** Enable it under Bunker → Pod Programs → Mods → Camera. In the story's 3D scenes and the 3D Viewer, click **CAM**, press **F6** or press both sticks together to position the camera. Use WASD to move, E/Q to rise or sink, Shift to speed up and the right mouse button to look. Scroll to change speed or hold Alt and scroll to zoom. On a controller, use the sticks to move and look, the triggers to sink and rise and A to speed up.
  - **TURN** (F7 or X) attaches the shot and eases around the character as they turn. A shot from behind stays behind, and a side view stays a side view. Movement uses the game's normal camera direction. **FIXED** (F8 or Y) follows movement while keeping the camera facing the same world direction. Both preserve your offset, pitch and zoom. Movement controls return to the character.
  - Click the selected mode or press F6 or both sticks to detach in place. Press F6 or both sticks again to return to the game camera. The buttons hide after three seconds. Click the scene to reveal them.
- Alt+Enter toggles fullscreen. Ctrl+B, Xbox View (Select/Back), or PlayStation Options opens the Bunker launcher. Press it again to return to the game.
  - **Bunker on Windows** – Press the D-pad to highlight a control, then move between controls with the D-pad. Press A or Cross to select, and B or Circle to dismiss a dialog or go back. Use left and right on sliders and drop-downs to change the value.
  - Move the right stick to switch back to the pointer. A or Cross taps or drags, and the left stick scrolls under the pointer.

## Playing with another window active

On Windows and Linux, both Global and JP keep **Background gamepad input** off by default. To play with a controller while working in another window, open **Bunker → Pod Programs → Controller → Settings**, set **Background gamepad input** to **On**, and select **Save**. The change takes effect without restarting.

Keyboard and mouse input stay with the active window. Return to the game to open Bunker. If another game also uses the controller, both games may respond to the same buttons.

## Cursor

On Windows and Linux, open **Bunker → Pod Programs → Controller → Settings → Cursor** and select **Save** after making changes.

- **Controller ring** defaults to **Auto-fade**. **Hidden** turns off the ring during play and in Bunker. Aiming and tapping still work, and A or Cross can confirm after a second at rest. **Always visible** keeps the ring on screen after aiming and makes A or Cross tap there until you switch to the mouse.
- **Mouse cursor** defaults to **System**. Choose **Custom** to import a PNG on either platform or a CUR on Windows. Images can be up to 4 MB and PNGs up to 2048 × 2048 pixels. Use a transparent background for the best result.
- Choose a size from 16 to 96 pixels. Click the enlarged preview to set the click point, use the arrow keys to fine-tune it and move the mouse over **Try here** to test it. Saving keeps a copy of the active pointer with your controls. **Reset mouse cursor** restores the system pointer when saved.

The mouse cursor applies to the game area. Bunker menus and window borders use their usual pointers.

## Display

Open **Bunker → Display → Window mode** and choose **Windowed** or **Borderless fullscreen**. Select **Save** to apply it now and use it on your next launch.

### Steam Deck frame pacing

On a Steam Deck, a fresh desktop profile uses the display refresh rate and a 720p render height. Saved Display settings take priority. The built-in [LCD screen](https://www.steamdeck.com/en/tech/deck) displays up to 60 Hz. The [OLED screen](https://www.steamdeck.com/en/tech) displays up to 90 Hz. Select **60 FPS** or **90 FPS** to match the active panel mode. The player requests VSync when the selected rate matches the reported refresh rate from 31 through 120 Hz.

For **120 FPS**, use an external display running at 120 Hz. Start at **640p** in **Bunker → Display**, with supersampling off and the GPU renderer enabled. Use a Steam frame limit that permits 120 FPS. At 120 Hz each frame has 8.33 ms. Test the same route twice after loading, then try **720p** if frame times stay consistent. A 120 FPS target can still miss deadlines in busy scenes.

If movement feels uneven, try **Low** in the game's graphics settings, **540p** and half-size textures in **Bunker → Display**. On Linux and Windows you can select Low directly and keep your chosen target above 30 FPS. **Game**, the 30 FPS cap and power saving retain their previous behavior.

Launching in Deck mode at **120 FPS** starts the managed heap at **416 MiB** to reduce collections during movement. This can use more memory. The game can still grow the heap. If you switched to 120 FPS during play, restart once for this memory setting to take effect. Frame queue settings stay under the control of the driver and compositor.

On **Low** and **Medium** at 60 FPS or higher, the player can reclaim managed memory when the game finishes unloading assets and space is tight. This can make a loading transition slightly longer and reduce pauses during play. A `Load GC` log entry shows how much memory was reclaimed and how long it took.

Steam launches that set `SteamDeck=1` select the Deck defaults automatically. If the profile is missing, use `REINCOMP_DECK=1 %command%` in Steam launch options. Use `REINCOMP_DECK=0` to test ordinary desktop pacing without changing the saved settings.

For diagnostics use `REINCOMP_DECK=1 REINCOMP_FRAME_STATS=1 %command%`. Compare the Steam frame-time graph with the `Frame stats` lines in `.reincomp/game.log` on native Linux (`.reincomp-jp/game.log` for JP), or `game/frame-state.log` in the Windows player folder under Proton. Each line covers 600 main-thread updates. `p99` is the 99th percentile interval, `over1.5x` counts intervals longer than 1.5 times the frame budget, and `padMax` is the longest controller update. These measurements include time spent waiting between updates. The Steam graph shows whether displayed frames also arrived evenly.

### 3D shadows and scene color

Open **Bunker → Display** on Windows or Linux. Save changes during exploration or a battle to see them in SDR or HDR.

- **Enhance shadows** sets shadow resolution to **High (2048)**, cast strength to **120%** and dark detail to **25%**. This sharpens cast shadows while keeping texture visible in dark areas. Try **Ultra (4096)** if edges still look jagged and your GPU has enough memory. Scenes with baked shadows may change very little.
- **Cast strength** at **100%** follows the game's lighting. **Dark detail** works even with cast shadows off. On Windows, restart to turn shadows back on if they were off at launch. **Reset shadows** restores the original lighting settings.
- **Scene color** adjusts saturation, hue, warmth, contrast and midtones. Saturation starts at **100%**. Choose **0%** for grayscale. **Reset colors** leaves the shadow and HDR brightness settings alone.

### Experimental HDR on Windows and Linux

Enable HDR for the game display in your operating system or compositor. Choose **GPU** and **HDR (experimental) → Scene HDR** in **Bunker → Display**, save and restart the game. HDR starts off. During play, **F9** switches between HDR and SDR while keeping your scene adjustments and saved settings.

Save brightness changes while HDR is running to try them immediately. Adjust **Paper white** until ordinary surfaces have similar brightness in both modes. Raise it if HDR looks dim. **Peak brightness** controls small lights and **UI brightness** controls menus and overlays.

The player reads floating-point lighting before the game's color grading compresses highlights. The graded image sets the colors. Large bright areas receive less extra brightness than small lights. Where the original lighting is unavailable, the player estimates highlights from the SDR frame. Screen-space movies and menus stay at UI brightness. Elements drawn by the scene camera can brighten with the scene.

Windows can use OpenGL and Direct3D 11 sharing (`WGL_NV_DX_interop2`) or an HDR-capable Vulkan surface. Proton and native Linux require Vulkan with HDR10 or linear scRGB presentation. The native Linux player uses X11 or XWayland. The game keeps SDR when the required output is unavailable. Check `data/hdr.log` on Windows or `.reincomp/hdr.log` on native Linux for the active output or fallback reason.

## Saves

Export a save backup from **Options** in Bunker. Sign in once on a new installation before importing.
The receiving device keeps its own event calendar, speed and custom banners, even if you import a ZIP or a single `game.db`.
To transfer external campaign checkpoints, use a ZIP backup from an updated player. Import the same pack and compatible story revision on the receiving device. The ZIP can carry checkpoint files for profiles in the save. Copying only `game.db` omits those files. Mod downloads and options stay on each device.
Set the schedule under **Pod Programs → Content** on a fresh installation.

For command-line backups, use the name of your EXE. In PowerShell, for example,

```powershell
.\NierReincarnation.exe -export-save backup.zip
.\NierReincarnation.exe -import-save backup.zip
```

## Known issues

- The game sometimes freezes during loading. Restart it.
- Audio past the first chapter and in-app purchases are untested.

## Credits

[Bunker](https://github.com/veritr1x/bunker),
[Lunar Tear](https://gitlab.com/walter-sparrow-group/lunar-tear) and
[Lunar Scripts](https://gitlab.com/walter-sparrow-group/lunar-scripts),
[Lunar Base](https://github.com/NMeliksah/lunar-base), the
[master data patcher](https://github.com/NavHobbyDev/lunar-tear-masterdata-patcher),
[Remill](https://github.com/lifting-bits/remill), LLVM, ANGLE and others listed
in [THIRD-PARTY.md](../THIRD-PARTY.md). NieR Re[in]carnation is by SQUARE ENIX
and Applibot.

[MIT license](../LICENSE). Changes are in [CHANGELOG.md](../CHANGELOG.md).
