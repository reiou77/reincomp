# re[in]comp

NieR Re[in]carnation for Windows and Linux. The game's ARM64 code is
recompiled to x86-64 and runs in the desktop Unity player, against the offline
server from [Bunker](https://github.com/veritr1x/bunker).

Unofficial hobby project, built with extensive AI assistance (OpenAI Codex and
Anthropic Claude). Not affiliated with SQUARE ENIX or Applibot.

## How to play

Supply your own original 3.7.1 ARM64 APK and its matching master data.
Keep the Android asset dump (7z or ZIP) for first launch.

| Edition | Package ending | Master data |
| --- | --- | --- |
| Global | `nierspww` | `20240404193219.bin.e` |
| Japanese (JP) | `nierspjp` | `20240405123139.bin.e` |

The builder detects the edition from the files. Japanese support requires
a builder with the JP runtime. Existing Global releases stay Global.
See [Japanese desktop setup](docs/japanese-desktop.md) for build options,
separate saves and updates.

Open [Bunker's web builder](https://veritr1x.github.io/bunker/), choose
**Windows**, select your APK and master data, then click **Build**.
Keep the downloaded EXE and PAK together and run the EXE.
Its launcher imports the assets and starts the game.

Bunker 2.0 opens the new overview by default, even before you sign in.
Press **Esc** to close a preview or go back one step. For the original
layout, turn off **Options → Use new design**. To switch back, choose
**⋮ → Use new design**. The launcher remembers your choice.

If you see a plain **Bunker setup** window with **Choose resource archive**
and **Copy extracted folder**, WebView2 couldn't start. You can still install
the game files and select **Deploy**. The in-game Bunker needs WebView2.
See [Restoring Bunker on Windows](#restoring-bunker-on-windows).

For Proton on Linux or Steam Deck, add the Windows download `NierReincarnation.exe` to Steam
as a non-Steam game and select Proton under **Properties → Compatibility**.
Keep the shortcut pointed at that same EXE after selecting **Deploy**.
See the [Proton gameplay checks](docs/proton.md) for the tested setup and how
to verify keyboard movement in a field or storybook scene.

To build from source instead, see [BUILDING.md](BUILDING.md).

### Build offline, without the web builder's site

Each [reincomp release](https://github.com/veritr1x/reincomp/releases/latest) has
`reincomp-builder-<version>.zip`: the web builder's own build code and precompiled
runtime for Windows and Linux, with a small program that serves them on your
computer only. Extract it, open `reincomp-builder.exe` (Windows) or run
`./reincomp-builder` (Linux), and choose your APK and master data in the page that
opens in your browser. The EXE, or the Linux TAR with its runtime already inside, is
saved in the `output` folder. It needs a web browser and no compiler, and makes no
network request. Without a window, with Edge, Chrome or Chromium installed:

```
reincomp-builder --apk <game.apk> --master 20240404193219.bin.e [--platform windows|linux] [--out <folder>]
```

The JP-only package is named `reincomp-builder-jp-<version>.zip`. A combined
`reincomp-builder-both-<version>.zip` accepts both pairs. For JP, use
`--master 20240405123139.bin.e` with the Japanese APK.
The program checks every file in its folder against the release it was made for.
The Android and iOS builds stay on the web builder.

### Play with RecompLauncher

1. Download `reincomp-<version>-windows-x64.zip` or `reincomp-<version>-linux-x64.tar.gz`
   from the [reincomp release](https://github.com/veritr1x/reincomp/releases/latest).
   Extract it into a writable folder. Linux requires the libraries listed in
   [Native Linux setup](docs/linux-web-builder.md).
2. In RecompLauncher, enable developer tools under **Settings → Developers**.
   Choose **Add a build** and select the extracted folder containing `recomplauncher.json`.
3. In **Easy Setup**, select the APK and master data for your package and
   your Android resource dump (7z or ZIP). JP uses the `reincomp-jp-<version>-…`
   packages. Once setup finishes, select **Play**.

Setup runs locally. RecompLauncher can back up and restore the Bunker save.
Its game settings include frame rate and sound on Windows and window mode on Linux.
On Linux, choose **On launch → Open Bunker** to use the graphical setup window.

### Restoring Bunker on Windows

Select **WebView2 help** in the plain setup window to see the error code.
If the runtime is missing, the player offers to run Microsoft's bundled
Evergreen installer. It downloads WebView2 over the internet after you
agree. Select **Retry** once it finishes, or press **Ctrl+B** again in the
game. On older builds, install the [Evergreen Bootstrapper from Microsoft](https://developer.microsoft.com/microsoft-edge/webview2/#download)
and restart the game. Your game files and save stay in place.

For offline use, close the game and extract **reincomp-webview2-x64.zip**
beside the game's EXE on a local drive. Run **Open Bunker.cmd** to use the
included runtime for this launch. Normal launches try the system runtime
first and can fall back to the adjacent **WebView2** folder.

If setup still looks plain, use
**Export logs** in that window, or close the game and run the following
in PowerShell from the EXE's folder, adjusting the EXE name as needed.

```powershell
& ".\Nier Reincarnation.exe" -export-logs reincomp-logs.zip
```

On older versions without this option, try opening Bunker once, close the
game and collect `.bunker-player\game\runtime.log` and `.bunker-player\data\game.log`.
For a folder install, look in `game` and `data` beside the EXE. Avoid sharing
`bunker-view.json`, which contains a session token.

### Play the TAR on Linux

On x86-64 Linux, choose **Linux** in [Bunker's web builder](https://veritr1x.github.io/bunker/)
and select a matching APK and master pair from the table above. The TAR
includes the game files prepared from those inputs. The example below uses
Global. [JP has its own archive and install folder](docs/japanese-desktop.md#linux).

Save `NieR-Reincarnation-Linux-x86_64.tar` and your resource dump
`resource_dump_android.7z` in your Downloads folder. Open a terminal and run
these commands for the first launch.

```sh
cd "$HOME/Downloads"
tar -xf NieR-Reincarnation-Linux-x86_64.tar
cd "NieR Reincarnation"
./Play.sh
```

The first launch downloads and verifies the runtime. On a Linux desktop,
Bunker opens in a window. Click **Choose** to select the resource archive or
an imported folder containing `assets/revisions`, then **Deploy**.
To launch directly from a terminal, use `./Play.sh --dump "/path/to/archive"`
or `./Play.sh --assets "/path/to/library"`.

To play again, run these two commands.

```sh
cd "$HOME/Downloads/NieR Reincarnation"
./Play.sh
```

For offline setup and system requirements, see [Native Linux setup](docs/linux-web-builder.md).

### Server ports

The launcher moves the local game, asset and account ports together. Select
an asset port from 8080 to 65535. For example, 11945 uses game port 11868 and
account port 6865. Saved changes apply the next time Lunar Tear starts.

- **Windows and Proton** — Open **Bunker → ⋮ → Modify server**, enter the asset
  port and select **Save**. During play, Ctrl+B opens Bunker. In the native
  setup window used without WebView2, enter the asset port and click **Save ports**.
  To return to port 38080, select **Defaults** (**Restore defaults** in the
  native setup window) and save. The launcher
  stores the choice in `data/launcher.json` inside the player installation.
  If a conflict prevents startup, run `"NierReincarnation.exe" -launcher`
  to open the settings before starting the server.
- **Native Linux** — Open **Bunker → ⋮ → Modify server**. From the terminal,
  run `./Play.sh --server-ports` or `./Play.sh --server-ports 11945`.
  The choice is saved in `.reincomp/server-ports.json` beside `Play.sh`.
  `./Play.sh --server-ports default` restores asset port 8080.
- **RecompLauncher** — Open the game's settings and choose **Server ports →
  Asset port**. This uses the same saved value as the platform launcher.
- **Bunker for Android and iOS** — In the web builder, choose the mobile
  platform, then **03 Build → Experimental :: Port offset**. Enter the asset
  port minus 8080 (3865 for asset port 11945). The generated APK or IPA uses
  that value. Changing ports on an installed mobile copy requires rebuilding
  the package. The Apple-silicon Mac build uses the same IPA.
- **Play on another computer's server** — Open **Bunker → ⋮ → Modify server**,
  choose **Another computer**, enter that computer's name or IP address as the
  **Server host** and select **Save**. **Check** says whether a Bunker server
  answers there on the ports shown, before you save. The launcher then starts
  no server and needs no game files. If the server cannot be reached, the
  launcher opens with the reason. After a change during play, close the game
  and start it again. Choose **This computer** to play on this computer again.
  Nothing is encrypted, so use your own network or a VPN.
- **Serve other devices** — Run `"Nier Reincarnation.exe" -server` or
  `./Play.sh --server`. It serves this installation's save and game files on
  every network this computer is on, at asset port 8080, without starting the
  game, shows this computer's name and address, and runs until it is closed.
  `-server=ADDRESS:PORT` (`--server ADDRESS:PORT`) opens it on one of this
  computer's addresses or another port; either part can be left out. Starting the game on the same computer without the `-server`
  flag will connect to the running server. Bunker's `docs/REMOTE.md` covers
  the phones and tablets.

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

Move with **WASD**, tap or hold **J** to attack, and press **K** to dodge.
Use **T** to cycle targets and **Q/E** to switch characters. The solid diamond
marks your character and the open diamond marks the enemy you are targeting.

See [Real-time battles](docs/real-time-combat.md) for controller bindings and
supported quests. The controls below describe the standard battle system.

## Controls

- Mouse or touch: tap and drag.
- Move with WASD, the arrow keys, the left stick or the D-pad. Hold Left Shift to walk, or toggle walking with Tab or a left-stick click (L3). A gentle stick tilt also gives you fine movement.
- Press R, Xbox X or PlayStation Square to toggle field auto-run when the Auto button is available.
- Aim with the right stick or swipe the DualSense touchpad with one finger. The controller ring fades after one second and hides as soon as you use the mouse.
- Press A, Cross or the DualSense touchpad to tap at the controller ring’s position. Esc, Mouse Back, B or Circle goes back. Space, Y or Triangle skips.
- On Windows and Linux, the controller also acts straight on the screen the game shows, and each of these has a key. Bunker → Pod Programs → Controller shows them with pictures and holds the settings.
  - Field: Menu (PlayStation Create) or M opens and closes the game’s menu. Once the ring has been still for a second, A or Enter uses the mark over something to examine, enter or talk to, and answers Yes where the game asks.
  - Dialogs: with the ring still, A or Enter presses OK (or Close when that is the only button). B or Esc cancels or closes; with an item’s pop-up open, B or Esc closes only the pop-up.
  - Menus: LB and RB (L1, R1) or Q and E move to the previous or next tab of the menu bar, and Menu or M opens Menu. The left stick and the D-pad scroll the list under the ring, up and down or sideways as the list runs; the mouse wheel and Page Up and Page Down scroll the list under the pointer, a sideways one too.
  - Battle: LB and RB or Q and E choose a character, and the ring rests on the chosen one. X and Y (Square, Triangle) or 1 and 2 use that character’s weapon skills, RT (R2) or 3 the character skill, LT (L2) or 4 opens the companion skills. D-pad up or F switches Auto, D-pad right or G double speed, the right-stick click (R3) or T aims at the next enemy in the order of their panels from the top (after the last, the first again), and Menu or M opens the battle menu.
  - On Windows, with two controllers connected, the one you are using is the one read.
  - On Linux the player reads the first joystick (`/dev/input/js0`) and the Bunker window draws the ring; R, Space, Tab, Left Shift, Mouse Back and the DualSense touchpad are Windows only.
- **Free camera.** Enable it under Bunker → Pod Programs → Mods → Camera. In the story's 3D scenes and the 3D Viewer, click **CAM**, press **F6** or press both sticks together to position the camera. Use WASD to move, E/Q to rise or sink, Shift to speed up and the right mouse button to look. Scroll to change speed or hold Alt and scroll to zoom. On a controller, use the sticks to move and look, the triggers to sink and rise and A to speed up.
  - **TURN** (F7 or X) attaches the shot and eases around the character as they turn. A shot from behind stays behind, and a side view stays a side view. Movement uses the game's normal camera direction. **FIXED** (F8 or Y) follows movement while keeping the camera facing the same world direction. Both preserve your offset, pitch and zoom. Movement controls return to the character.
  - Click the selected mode or press F6 or both sticks to detach in place. Press F6 or both sticks again to return to the game camera. The buttons hide after three seconds. Click the scene to reveal them.
- Alt+Enter toggles fullscreen. Ctrl+B, Xbox View (Select/Back), or PlayStation Options opens the Bunker launcher. Press it again to return to the game.

In reincomp, open **Bunker → Display → Window mode** and choose **Windowed** or **Borderless fullscreen**. Select **Save** to apply it now and use it on your next launch.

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

```
reincomp.exe -export-save backup.zip
reincomp.exe -import-save backup.zip
```

Backups use Bunker's format, so a save moves between phone and PC. Sign in
once on a fresh install before importing.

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
in [THIRD-PARTY.md](THIRD-PARTY.md). NieR Re[in]carnation is by SQUARE ENIX
and Applibot.

MIT licensed; see [LICENSE](LICENSE). Changes are in [CHANGELOG.md](CHANGELOG.md).
