# Changelog

What changed, newest first, by date and area. A release's heading comes
above the dated sections it holds.

## 1.4.0 (2026-12-19)

### Bunker 2.5.0

- **Top bar.** Bunker's button is in place from the first frame and stays
  there: the stamina and gem counters no longer slide, and the row no longer
  jumps back and forth on pages such as Summons and Loadout.
- **Mama's notice.** With Everything open, the dots under Mama's notice no
  longer run off both sides of the screen: the dots that fit on the notice
  are shown around the current one, with an arrow at each end that has more.
- **Phones.** Plain Bunker on Android and iOS gets the D-pad focus on menu
  screens and the Native gamepad movement setting, and D-pad left uses the
  rightmost character's first weapon skill in real-time battles again.

### Controllers

- Screens with hundreds of controls, such as the Recollections of Dusk
  loadout, stay smooth while the D-pad focus finds its way around them.

### Real-time battles

- A wave's enemies open out instead of standing packed together, and later
  waves no longer appear right in front of the party. Between waves the
  camera follows the party to the next stage.

### Desktop

- `frame-times.log` keeps each second's FPS and worst frame and a line for
  every dropped frame, with the time and the scene, for reporting stutters.
- The web builder retries a dropped download instead of ending the build
  with "Failed to fetch".

## 1.3.0 (2026-12-19)

### Bunker 2.4.0

- **Summons.** Summons draw the regular series' general pool from the game
  data, growing with the calendar; **Everything open** draws the whole
  end-of-service pool. A character's weapon comes with the character and is
  never drawn alone, event costumes are no longer featured, and a repeat
  character pays 20, 16, 14, 12 or 10 texts by prize rank.
- **Japan.** A Japanese installation's Original calendar replays Japan's own
  history from its launch, and Japan's summons from launch to spring 2021 are
  back, with their art.
- **Notices.** Each of the 26 Japan-only summons you can opt into on Global
  has its own notice, with its banner, draws, featured characters and
  guarantees.
- Also from Bunker 2.3.0: save imports from official account dumps, restored
  event rewards and Variation boxes, and the 1.2 bug report fixes.

### Controllers

- **Native gamepad.** The D-pad moves a focus between the game's own controls,
  A and B press them, Y skips Recollection stories, and the left stick walks
  through the game's own movement.
- **Background input.** Windows and Linux can read a gamepad while the game
  is not focused, if you opt in from the controller settings. Phantom
  joystick input is ignored, and the active gamepad switches to the one you
  use.

### Desktop

- The Low preset keeps its frame pacing, and garbage collection pauses are
  shorter. Steam Deck sessions target 120 FPS.
- Windows and Linux builds stage the regional language packs and Archive
  translations.
- RecompLauncher keeps the Global and JP setup inputs apart and names a
  mismatched file before setup.

## 1.2.0 (2026-12-17)

### Building from source

- Local desktop releases and portable EXE builds use the native compiler
  by default for Global and JP. Pass `--browser` to opt in to browser
  compilation. The online builder works as before.

### Shared servers and portable mods

- Windows and Linux launchers can pair with a Bunker 2.2.0 multiplayer host. Use the address provided by the host, then sign in to your player account. Local play remains the default.
- Use **My player** for settings shared across installations and **This device** for overrides on one installation.
- Mod authors can add portable WebAssembly controls and overlays to field scenes. See the [field controls example](https://github.com/veritr1x/reincomp/blob/v1.2.0/docs/game-hooks.md).

### Bunker 2.2.0

- **Monthly Mama Medals.** Spend medals from July 2021 through December 2022
  in all 18 exchanges under **Everything open**. **Original calendar** opens
  each exchange while its medals are valid. Mama Points keep their own shop.
- **Fresh builds.** Overview shows the same **Everything open** banner and
  counts as applying the preset by hand. On an existing installation, choose
  **Content → Everything open → Apply everything** once to refresh the shops.
- **Hard enemies.** In **Pod Programs → Mods → Challenges**, choose a multiplier
  and enable **Include Subjugation bosses** to use it in Subjugation. This
  setting starts off. Rewards still depend on your score.
- **Language.** You can now choose Simplified Chinese in Bunker.

### Controls and stability

- **Steam Deck.** Frame pacing now adapts to refresh rate changes while you play. See the [display guide](https://github.com/veritr1x/reincomp/blob/v1.2.0/docs/playing.md) for frame rate settings and diagnostics.
- **Keyboard and controller.** In **Pod Programs → Controller**, set different
  bindings for Field, Menus, Battle, Real-time and Camera. Test your changes
  before saving. Each platform keeps its own settings.
- **Windows and Linux.** Hide the controller ring or keep it visible. Import
  a PNG as your mouse cursor and choose its size and click point. Windows
  also accepts CUR files.
- **Linux.** Fixed a blank Bunker panel with `No provider of glViewport`
  after graphics library updates. Bunker now uses the system's OpenGL ES
  libraries and can recover in 2D without changing the game's renderer.
- **Windows.** Fixed a possible freeze when garbage collection interrupted
  a thread holding a file or memory allocation lock.

## 1.1.0 (2026-12-16)

### Bunker 2.1

- **Content and Calendar.** Open or close all matching banners beside the
  filters. Medal shops are on the Content screen. The calendar groups
  launch-week summons and events separately.
- **Optional summons for Global.** In **Content → Summons → Filters**, choose
  **JP only** to browse 26 additional summons with English notices. They
  stay off by default. Choosing the Lars or Rion summon also selects its
  linked Record event.
- **Windows controller navigation.** Use the D-pad to move through Bunker,
  A or Cross to select, and B or Circle to go back. Press left or right to
  adjust a slider or change a drop-down selection. [#28](https://github.com/veritr1x/reincomp/issues/28)
- **Navigation and performance.** Return from the Archive to the editor
  you came from. Pages reuse images, styles and fonts, and hidden views
  pause their background effects. The Windows launcher now applies the
  selected theme before showing the window.

### Playing and creating

- **Mods.** Manage built-in options and external ZIP packs from **Mods**.
  Set pack order and options there. The [picturebook editor](https://github.com/veritr1x/reincomp/blob/v1.1.0/docs/picturebooks.md)
  lets authors draw a walkable path and add interactions to a scene.
- **Real-time battles.** The optional [experimental mode](https://github.com/veritr1x/reincomp/blob/v1.1.0/docs/real-time-combat.md)
  adds attack chains, dodges timed to enemy hits, and follow-up attacks
  against staggered enemies. Basic attacks now recover faster, so you can
  move sooner after switching characters. This mode stays off by default.
- **Force Bonus.** Eligible quest clears now award mission credit when
  the party meets the required Force margin, including rental parties.
- **Linux graphics.** Choose AMD FSR 3.1 or NVIDIA DLSS on supported
  hardware. Select **Native AA** with DLSS for DLAA.
  See the [Linux guide](https://github.com/veritr1x/reincomp/blob/v1.1.0/docs/linux-web-builder.md)
  for GPU requirements.
- **Japanese edition.** On Linux, Japanese preferences are now separate
  from Global so switching editions keeps the correct language. Mama’s
  News uses a fallback Map illustration when the original slide is missing.

[Build the player](https://veritr1x.github.io/bunker/) with the APK and
master file from the same edition. Keep Global and Japanese installs in
separate folders to preserve their settings and saves.

## 1.0.5 (2026-12-15)

- **Japanese APK support on Windows and Linux.** Choose your original
  3.7.1 ARM64 APK in the [Bunker builder](https://veritr1x.github.io/bunker/).
  Pair the Japanese APK with `20240405123139.bin.e` or the Global APK
  with `20240404193219.bin.e`. The builder checks both files locally and
  tells you which file to change if the editions differ.
- **Separate installs.** Keep the two editions in separate folders.
  Each has its own saves and settings, and the updater checks the edition
  before installing. The [Japanese setup guide](https://github.com/veritr1x/reincomp/blob/v1.0.5/docs/japanese-desktop.md)
  covers the offline builder and RecompLauncher packages too.
- **Save imports.** Bunker 2.0.6 keeps the receiving device's calendar,
  speed and custom banner choices when importing a ZIP or `game.db`.
  If an earlier import already reset the calendar, select it again
  in **Pod Programs → Content**.

## 1.0.4 (2026-12-14)

- **Chapter missions.** Bunker 2.0.5 now awards chapter completion
  after the final quest on the required difficulty. It also fixes the
  Quest 4 mission in Chapter 12.
- **Main quest totals.** The opening scene no longer counts as a win.
  Clearing three quests, quitting the fourth and then beating it gives
  you four clears. A successful replay still counts.
- **Existing saves.** On Global and Japanese saves, Bunker corrects
  excess unclaimed progress that it can verify from your quest history.
  You keep any rewards you already claimed.

## 1.0.3 (2026-12-14)

- **Smoother 3D menus on Windows.** With NVIDIA DLSS (including
  DLAA) or AMD FSR 3.1 enabled, the game smooths 3D scenes in menus at
  full resolution before drawing text, icons and banners. Your gameplay
  quality setting stays the same.
- **Choose banners.** Open **Pod Programs → Content patcher → Custom
  banners**. Tap a picture for details and use the checkbox to change
  what opens. Filter the list, edit matching banners together, then
  review your changes before applying.
- **Summons and events.** Check featured rewards, draw costs, guarantees
  and exchanges. Record, Variation and Bonus cards show the whole cover
  and list quest counts, recommended Force, stamina and first-clear
  rewards where available. If you only see **Exchange** after updating,
  launch the game once and reopen Content.
- **Missing banners.** Bunker 2.0.4 lets you close the paid Abyssal
  Weapon and Abyssal Prisoner summons independently. The regular banner
  can stay open. Use **Closed** to find banners hidden by older edits.

[Open the builder](https://veritr1x.github.io/bunker/) · [Bunker 2.0.4](https://github.com/veritr1x/bunker/releases/tag/v2.0.4)

## 1.0.2 (2026-12-14)

- **Summons.** Fast mouse wheel scrolling now moves through the banners
  one step at a time on Windows and Linux. Reverse direction to cancel
  any remaining steps. This works in Premium, Chapter and Event.
- **Windows.** The game can pick up wheel input again when you return
  from Bunker, even if keyboard focus takes a moment to return.
- **Theme.** Choose Light or Dark in Pod Programs or Archive and the
  launcher remembers it when you go back or restart.
- **Bunker 2.0.3.** Long banner names wrap, the Content popup keeps its
  Close button in reach, and the controller guide and second screen
  are easier to read.

[Open the builder](https://veritr1x.github.io/bunker/) · [Bunker 2.0.3](https://github.com/veritr1x/bunker/releases/tag/v2.0.3)

## 1.0.1 (2026-12-14)

- **Linux launcher.** Fixed a blank Bunker window when WebKit could not
  create a GBM buffer. This also covers the in-game panel. You can still use
  the GPU for the game and 3D previews in the Archive.
- **Linux gameplay.** Fixed rapid flashes between light and dark frames on
  Mesa D3D12, including on WSL. Other graphics drivers keep their settings.
- **Bunker 2.0.2.** On Android, opening the overview no longer shows the
  classic launcher while the page loads. Cancelling a file picker or
  exporting a backup keeps you on the same page.

[Open the builder](https://veritr1x.github.io/bunker/) · [Bunker 2.0.2](https://github.com/veritr1x/bunker/releases/tag/v2.0.2)

## 1.0.0 (2026-12-14)

re[in]comp 1.0 ships with Bunker 2.0.1. The new overview is on by default,
including before you sign in. Open **Options → Use new design** to switch
to the original launcher. Bunker remembers your choice. You can switch back
from the **⋮** menu.

- **Overview and navigation.** Check your chapter, stamina, gems, gold, missions
  and collections in one place. Press **Esc** to close artwork and dialogs
  or go back one screen. Open **Options → Exit** to leave the game.
- **Pod Programs.** Choose all content, a custom selection or the calendar.
  Filter banners and preview rewards. Browse illustrated decks, compare two
  teams and inspect all three Subjugation phases. Filter costumes by series
  and check balances before editing items.
- **Archive.** Open matching entries from Pod Programs, browse collections,
  zoom artwork and preview models against 2D backgrounds or 3D scenes.
- **Linux playback.** Character pages now load voice samples without closing
  the overlay. The viewer can render 3D scenes. As with story playback,
  install FFmpeg for movies in the Archive.
- **Android touch controls.** Bunker 2.0.1 keeps the controller ring hidden
  when a battle is played using touch alone.
- **Real-time battles.** Try direct control in supported quests under
  **Pod Programs → Mods → Battle**. Turn-based play stays the default.
- **Rendering.** The upscaling slider runs from Ultra Performance to AA.
  Supersampling is a separate, demanding option. Idle and hot settings
  keep the current frame rate by default.
- **Known issue during WSL testing.** On our Mesa D3D12 setup, some menu
  images appeared solid red and the screen briefly flashed red. The Enhance
  icon also appeared red in the same test environment on 0.7.3.
- **Windows setup.** If WebView2 cannot open, use the native setup window
  to install resources, repair the web runtime or launch the game.

- **Windows and Proton.** Story Quests such as Moon 5 on Very Hard could get stuck at 33.33% after a failed scene conversion. The player now retries the conversion the next time you enter the quest. You can keep your existing cache. Issue 20.
- **Story.** Entering Chapter 1 through the main quest door in the Cage now continues past the opening movie to *Windblown Sand*. The fix is included in the bundled Windows and Linux servers.
- **Windows and Linux display.** Adjust 3D shadow resolution, cast strength, dark detail and scene color in **Bunker → Display**. **Enhance shadows** applies the High preset. Saturation defaults to 100%.
- **Experimental HDR.** Enable Scene HDR with the GPU renderer and restart. Save brightness changes during play and press F9 to compare with SDR. Windows, Proton and native Linux keep SDR when HDR output is unavailable.
- **Free camera.** After framing a shot, choose **TURN** (F7 or X) to turn with the character or **FIXED** (F8 or Y) to follow at a fixed angle. Press F6 or both sticks to detach in place. Camera buttons hide after three seconds and reappear on a click.
- **Startup.** On Windows and Linux, enable **Skip splash screens and startup videos** in **Pod Programs → Mods → Startup** to skip the opening screens and automatic login movies. The change takes effect on the next launch.
- **Mods.** Skip Mama’s daily news under **Startup**. Under **Interface**, hide the mission and gift counts or Mama’s roulette button. Rewards remain available to claim manually.
- **Performance.** Windows, Proton and native Linux spend less CPU time on repeated Unity callbacks and type lookups in 3D scenes, menus and battles. The player releases startup data and asset buffers sooner. Native Linux can load cached bundles without starting the converter. Windows and Proton prepare story movies in the background so the game can keep drawing frames while the decoder opens.

## 0.7.3 (2026-12-12)

Includes [Bunker 1.17.3](https://github.com/veritr1x/bunker/releases/tag/v1.17.3).

### Fixed

- **Linux.** The Bunker button now appears beside Notices in the field and menu headers. In fullscreen on X11, opening Bunker also releases the game's mouse grab so you can click the panel.
- **Chapter 7.** The final quest now leads into the next chapter. If your save was already stuck on a white screen, restart the game after the result screen to continue.
- **Pod Programs.** The default inventory now holds 2,000 weapons. Existing saves get the extra space automatically, and custom limits stay in place. Grant All Missing reports how many slots you need. Gift search now finds “slabs” and “costumes” and prevents sending a duplicate costume when the game would give nothing in return.
- **Imports.** On Windows, Bunker waits for other programs to release locked files. If the final move fails, running the same import again reuses the completed extraction on Windows and Linux.

## 0.7.2 (2026-12-12)

Includes Bunker 1.17.2.

### Fixed

- **Story characters: "The Moon V" leads on to the Black Scarecrow.** With Hina or Yuzuki replaced by a story character (9S in the report), the chapter stopped after the platform's ride: you could walk but not reach the fight. Bunker 1.17.2 serves the tower's sixteen scenes that caused it in a form any character can play. Seen with 9S in "The Moon V" on Linux; the other scenes were not played. Issue 25.
- **Windows: AMD FSR on Radeon GPUs, a likely fix.** With FSR chosen, a Radeon RX 6600 crashed in AMD's OpenGL driver (`atio6axx.dll`) as the upscaler started, and the game then played without it. The game closed the handles of the textures and semaphores it shares between Vulkan and OpenGL right after handing them to OpenGL, which AMD's driver does not survive; it now keeps them until the upscaler is closed. Another project fixed the same crash on the same driver (26.11.2) this way. Not yet confirmed on a Radeon here. If FSR stayed off after a crash, this update tries it again.

### Changed

- **Server ports is now Modify server, and easier to read.** Open it under ⋮ → Modify server. You choose **This computer** or **Another computer**; the host field shows only for another computer. **Check** tells you whether a Bunker server answers there before you save.
- **Windows:** when an upscaler crashes the game at its start, the logs pin the call. `fsr31.log` says when AMD FSR is created, when the first Vulkan commands are submitted and which thread the setup runs on, and `runtime.log` lists the callers of the crash as DLL and offset. A Radeon RX 6600 on 0.7.1 crashed with FSR 3 in AMD's OpenGL driver (`atio6axx.dll`) after the last line of the setup, and the logs could not say whether FSR's creation had finished.

## 0.7.1 (2026-12-11)

Includes Bunker 1.17.1.

### Added

- **Free camera (Windows and Linux).** Fly the camera yourself in the story's 3D scenes and the 3D Viewer. Turn it on under Pod Programs > Mods > Camera. Then F6, the CAM button at the top left of the scene, or both sticks of a controller pressed together switch it on and off.
- **Controls while flying:** W A S D move, E and Q rise and sink, hold the right mouse button to look, Shift is fast, the wheel changes the speed. On a controller: left stick moves, right stick looks, the triggers sink and rise, A is fast.
- **Play on another computer's server.** Under Server ports, Server host takes the name or IP address of a computer that runs a Bunker server. The save, Pod Programs and the Archive then come from that computer, and this one needs no game files. Leave it empty to play on this computer. By neverether (pull request 26).
- **Serve other devices.** Start with `-server` on Windows or `./Play.sh --server` on Linux and phones, tablets and other computers on your network can play this computer's save. There is no password and no encryption, so use it on your own network or a VPN.

### Changed

- **Windows:** when an upscaler crashes the game at its start, the logs say more. `fsr31.log` has a line after each step of its setup, and `runtime.log` names the DLL the crash was in. A Radeon RX 6500M crashed with FSR 3 before AMD's FidelityFX was reached, and the logs could not say where.

### Fixed

- **Windows:** the game no longer stops at its start with exit status 130 when another program's memory took the address the game needs. The game's memory is now reserved before Unity loads.
- **Linux:** starting a cleared quest from the quest list no longer closes the game with "terminating with uncaught exception of type Il2CppExceptionWrapper".
- **Windows:** when the game stops at its start, the launcher's message names `game/runtime.log`, which holds the player's own output.

## 0.7.0 (2026-12-10)

Includes Bunker 1.16.4.

### Changed

- **The Windows build is two files.** The web builder and the offline builder now give `NierReincarnation.exe` (the launcher) and `NierReincarnation.pak` (your game data). Keep them in one folder and under the same name. Windows Defender flagged the single large EXE on some computers.
- **Existing installs keep working.** After this update, a one-file install becomes two files the first time it starts.

### Fixed

- **Windows:** the EXE's properties now say what it is: product re[in]comp, its version and description.

## 0.6.6 (2026-12-10)

Includes Bunker 1.16.4.

### New

- **Battle mods in story battles.** BATTLE MODS has a new Story Battles row, off by default. With it on, No death, One hit and Zero cooldown also work in quests and story battles (Bunker issue 26).
- **Offline builder** (issue 24). `reincomp-builder-<version>.zip` builds the Windows EXE or the Linux download from a folder on your computer, without the web builder's site and without a network. The README says how to use it.

### Fixed

- **Summons:** Pod Programs > Content with Choose opens the medal exchanges of the chosen summons only, instead of nearly all of them.
- **Controller:** Start no longer opens an empty menu during a 2D weapon story.
- **Linux:** a change in Pod Programs, such as the language, sends the game back to its title screen at once, as on Windows (issue 22).
- **Linux:** the title screen is no longer black after the game returns to it (issue 23).
- **Linux:** starting from Steam no longer leaves a crash report for `file` each time (issue 21).

## 0.6.5 (2026-12-08)

Includes Bunker 1.16.1.

### New

- **Italiano.** Pod Programs > Language offers Bunker's first built-in translation, for the game's text and Pod Programs.
- **Software renderer.** Pod Programs > Display has Renderer: GPU or Software. Software draws on the CPU, for a graphics driver that crashes the game or leaves it black. It is slow, and FSR and DLSS are unavailable with it. If the game crashes on the GPU before it draws, the next start uses Software and says so.
- **Linux:** the Bunker pane and the game's own pages are inside the game's window, as on Windows.

### Faster

- **Linux:** every frame is drawn above 30 FPS (issue 18, 25 FPS on a Steam Deck). At 60 or 144 the game used to show about 30 frames a second.
- **Linux:** the player uses less CPU.

### Fixed

- A starting game no longer shows a "Refresh" dialog reading "unknown" after a change in Pod Programs.
- **Windows:** the game starts from a folder with square brackets in its name, such as "NieR Re[in]carnation".
- **Windows:** Escape leaves an Anecdote's sheet and the game's other web pages again.
- **Linux:** the crash after a summon confirmation is fixed. Bunker's game-code fixes now apply on Linux as on Windows.
- **Linux:** the Windows player's story and menu fixes now apply on Linux too, such as the Special Gift Roulette's video and the Guerrilla timetable's Force Unlock button.
- **Linux:** a fatal error's message reaches the player log before the game closes.

### Known issues

- **Linux:** with Renderer: Software, the game can close when the world map is left quickly after switching chapters.
- **Linux:** closing the game while it waits for a new player's name does not end it. The save is kept.

## 0.6.4 (2026-12-05)

Includes Bunker 1.15.3.

### New

- **Summons:** Pod Programs > Content decides every summon on the Summons screen (463, not just the 155 home banners) and gives each its own name.
- **Windows:** DLSS uses NVIDIA's transformer model at every quality, DLAA included. The Display page's Sharpening applies to DLSS as it does to FSR.

### Fixed

- **Windows:** AMD FSR and NVIDIA DLSS are sharper. The picture was soft, and smeared at Performance and Ultra Performance.
- **Linux:** menus and the Summons screen no longer slow to a slideshow after 4-star summons.
- Event login bonuses give the stamps of the days a faster Original calendar skips.
- Deck Builder's All maxed deck is written as it is shown.

### Known issues

- **Linux:** closing the game while it waits for a new player's name does not end it. The save is kept.

## 0.6.3 (2026-12-05)

- Windows and Linux include Bunker 1.15.1: a new player chooses the voice language (English or Japanese) before the name, on the game's own settings screen cut down to that choice. It applies at once, is asked once per device, and players who are not new never see it.
- Windows: AMD FSR on Radeon GPUs. With FSR 3, FSR 4 or DLSS chosen, the game crashed at start on a Radeon RX 6600 and an RX 7800 XT. The game's Vulkan device now turns on the features AMD's FidelityFX uses when the GPU has them (subgroup size control among them), which is the likely cause; it is not yet confirmed on a Radeon. FSR 4 is offered to Radeon RX 7000 and 9000 series GPUs only, and older Radeons get FSR 3.1.
- Windows: NVIDIA DLSS only on NVIDIA GPUs. Pod Programs > Display offers it only when an NVIDIA GPU is installed, and with DLSS chosen on another GPU the game plays without an upscaler instead of switching to FSR.
- Windows: if an upscaler crashed the game while starting, the next start plays without it; choosing another upscaler, or updating, tries again. fsr31.log names the upscaler asked for, the GPU and each step, so a report shows where it stopped.
- Build: release/desktop.py build --native compiles the Windows EXE with native tools instead of the browser builder's WebAssembly ones, byte for byte the same EXE in about half the time. 0.6.3 was built this way. The browser build stays the default.
- Known issue on Linux: closing the game while it waits for a new player's name does not end it; the save is kept. Closing during play is not affected.

## 0.6.2 (2026-12-04)

- Windows and Linux include Bunker 1.15.0. Pod Programs' Content section chooses summons, Record events, Variation events and Bonus quests by family or one by one, with each banner's lineup, quests and rewards behind its i, and a saved player can be deleted from its page after a backup.
- Every Pod Programs link into the Archive opens it on desktop: the Content section's costume and weapon portraits as well as the timeline's summons and events. The build stops if a link is left unrewritten.

## 0.6.1 (2026-12-03)

- Windows and Linux include Bunker 1.14.1: a Lost Archive the game offers in the Cage can be claimed again, Pod Programs' Grant all missing and Upgrade all weapons leave Dark Memory weapons out unless their new box is ticked, and granted rows are marked in the theme's colours.
- The game starts at the saved BGM, sound effect and voice volumes. They were applied before Unity's audio mixer took changes, so every start played at the standard levels while Settings showed the saved ones.
- Windows: field characters no longer run fast for about a second after a load, a dialogue, alt-tab or the idle frame rate. The physics step now follows faster frames at once.
- Windows: the launcher opens no terminal window beside the game. Started from a terminal, it writes there and no longer waits for Enter after a failure.
- Pod Programs on Windows and Linux no longer adds an untranslated Archive link to its menu; the launcher and the in-game Bunker open the Archive, and the Content tab's timeline still links to it.
- The release is built by `release/desktop.py` from this repository instead of hand-copied scripts, and every kit's launcher is checked to be a windowed program.

## 0.6.0 (2026-12-03)

- Windows and Linux include Bunker 1.14.0. A controller now plays the game directly on both: LB and RB choose a character or a menu tab, X, Y, RT and LT use skills, the D-pad switches Auto and double speed, R3 aims, and Menu opens the battle menu, the game's menu or the field's menu. Once the cursor ring has faded, A presses a dialog's OK, answers Yes where the field asks or uses the mark in front of you, and B and Escape close an item's pop-up. Keyboard keys cover the same actions (Q, E, 1 to 4, T, M, F, G, Enter). Pod Programs gains a Controller page with a guide and the settings. Linux now reads Xbox and PlayStation controllers itself; it has no DualSense touchpad support.
- Windows offers AMD FSR 4 and NVIDIA DLSS beside FSR 3.1 on Bunker's Display page. FSR comes from AMD's FSR SDK 2.4.0 Vulkan runtime: FSR 4.1.2 on Radeon RX 6000 cards and newer, FSR 3.1.6 elsewhere. DLSS 310.9.16 runs on GeForce RTX cards through a small MSVC-built bridge to NVIDIA's NGX library. A choice the GPU cannot run falls back to FSR 3.1, and `fsr31.log` names the upscaler in use. DLSS and the FSR 3.1 fallback were tested on an RTX 4090; FSR 4 itself has not been run on a Radeon card yet.

## 0.5.5 (2026-12-01)

- Windows and Linux now include Bunker 1.13.0. Pod Programs adds the Mission Editor, story character and costume selection, and desktop portraits for Deck Builder and the character chooser.
- Clearing main-story quests now advances the Anecdote panel and other missions that count story clears.

## 0.5.4 (2026-12-01)

- Linux field movement now runs at the same speed at 30 and 120 fps, including on the Cage stairs.
- The Windows player can replace its running executable during a self-update. If another copy still holds the file open, closing it lets the update be retried.
- Summon banners settle into place at higher frame rates so the Summon buttons respond after a swipe. The field path controller also skips an unused diagnostic string.

## 0.5.3 (2026-12-01)

- Windows starts the game while it indexes the imported library. On a mechanical drive, the first-launch cache check dropped from 32 minutes to a median of 53 milliseconds. Existing private files keep their contents, and matching new downloads share storage with the import.
- Windows reuses recent Octo file lookups, preloads frequently used login assets during the splash screen on hard drives, and builds the story scene index once during loading.
- Windows and Linux include Bunker 1.12.31. Photo spots now appear in the Photo App after a visit. This update also includes the campaign quest-skip and Arena opponent force fixes from Bunker 1.12.30.

## 0.5.2 (2026-11-30)

- On Windows, **When idle** now paces complete frames at up to 30 fps. Input restores the selected frame rate immediately, and story battles keep that rate throughout the fight.
- Fixed a Windows crash that could close the game during a scene change, including on the way to Mama’s Room after quest 21. The player now passes Unity exceptions back to the game so its own handlers can run.
- The native Linux player includes the updated shared runtime and the 0.5.2 launcher.

## 0.5.1 (2026-11-30)

- Built on Bunker 1.12.29, which now carries the server and Pod Programs changes that 0.5.0 applied on top of Bunker: the game-rule fixes, the Pod Programs fixes and the Archive, save and menu speed work. Windows and Linux behave as in 0.5.0; the Linux server gains the changes that only the Windows server had.
- Hard enemies: an installation that had the multiplier on before 0.5.0 is also rebuilt by Pod Programs itself if the launcher's own update did not run.
- The Windows player, its game code and the Linux game library are those of 0.5.0.

## 0.5.0 (2026-11-29)

- Hard enemies keeps the original enemy stats in main-story fights where the game supplies your party, including Dimos's battle in Arc 1, Chapter 3-1. Existing installations with the multiplier enabled update on launch.
- Event achievements now check the selected difficulty. City of Discontent and A Distant Peak also check the event and, where required, the quest number. Existing saves recheck unpaid progress while keeping rewards already collected.
- Export Logs now includes the previous run, so restarting after a crash retains the failed session's logs.
- Event login cards on Windows and Linux save each stamp with its gift. Signing in again on the same game day no longer pays the same event reward again, including after a calendar rewind.
- The Windows updater retries when the previous player executable is briefly locked and reports persistent access failures with recovery instructions.
- On Windows, the player handles picturebook and battle animations that finish after their actors unload. This addresses crashes during story transitions and when leaving a battle. The local server also keeps the post-battle field checkpoint and reports a save failure if a quest clear cannot be written.
- The Windows Archive opens Records, Schedule and model lists with fewer repeated file and database reads. Weapon stories, artwork and viewer links still follow the installed resources. Pod Programs also refreshes costume, weapon and memoir ownership after edits.
- The game refreshes the Friends list after an offline recommendation is accepted. The enhancement preview uses the projected level when displaying EXP, and the 3D Viewer includes the missing photo-overlay branches.
- The Windows and Linux bundle converters prepare common Unity field names ahead of time. The Linux launcher skips unnecessary display queries and can start the player when the X display probe stops responding.

## 0.4.0 (2026-11-29)

- Native Linux now has the **Bunker** in the game. Press Ctrl+B, Xbox View or PlayStation Options to open it over the game, as on Windows: Pod Programs, the Archive, and Options with **Stop Lunar Tear**, **Export logs**, themes, server ports and save import and export. Press it again or select **Back to the game** to return. A controller moves a cursor in the Bunker while it is open.
- The game's own pages, such as **Notices**, now open on native Linux.
- The Linux runtime carries its own window and web engine, so the launcher window needs no GTK, WebKit or Python packages from the system. It needs glibc 2.38 or newer (Ubuntu 24.04, Debian 13, Fedora 40); on older systems the game still starts from a terminal, without the Bunker window. The runtime download grows from 260 MB to 360 MB.
- Bunker **Display** on native Linux sets the window mode, resolution, frame rate and texture detail, also while the game runs. With no saved settings the game now starts in a 1600 × 900 window at 144 fps, as on Windows. Idle frame rate and the shadow, reflection and bloom switches are not available on Linux yet.
- **Update and restart** updates a native Linux install in place when it was built with Bunker 1.12.28 or later: the new runtime is checked against the release before anything changes, and the save, resources and settings stay. Earlier Linux installs update by building again in the web builder.
- The Content Patcher works on native Linux installs built with Bunker 1.12.28 or later, which keep the original master data.
- Windows and Linux now run the same launcher. The Windows and Linux players carry Bunker 1.12.28, and the web builder builds Bunker 1.12.28 for every platform.
- The native Linux game library was rebuilt for this release and tested under emulation with software graphics through the title screen, menus, Notices and the Bunker. If a Linux build misbehaves in play, report it with **Export logs**.

## 0.3.15 (2026-11-26)

- The Windows and Linux players now carry Bunker 1.12.27, which brings **Daily Quests** back to Subquests in the first weeks of an Original calendar loop. The web builder builds Bunker 1.12.27 for every platform.

## 0.3.14 (2026-11-26)

- Fixed **Stop Lunar Tear**, updates and Pod Programs changes leaving a frozen game window. The game sometimes does not finish closing; the launcher now ends it after 10 seconds and carries on.
- When Windows closes a game that stopped responding, the launcher now says so and points to **Export logs** instead of an empty game.log.
- Fixed "The Windows player is missing its packaged Global master data" when returning to the launcher before the game resources were imported.
- The Windows and Linux players now carry Bunker 1.12.26. The web builder builds Bunker 1.12.26 for every platform.

## 0.3.13 (2026-11-26)

- The Windows and Linux players now carry Bunker 1.12.24. The web builder builds Bunker 1.12.24 for every platform.

## 0.3.12 (2026-11-26)

- Fixed the first launch of EXEs built with the web builder since 0.3.10. The installation stopped while preparing the APK assets and nothing was installed. If you updated to 0.3.10 or 0.3.11, build a new EXE and run it in the same folder. Saves in `.bunker-player/data` are kept.
- When the Windows player cannot start, it now shows the reason in a window. It also clears folders left by an interrupted installation.
- When the Windows player starts the game directly and needs to check its game files for cache sharing, a small window shows the progress.

## 0.3.11 (2026-11-26)

- Windows opens Subquests faster by narrowing each quest's schedule lookup and deferring artwork for offscreen rows. On a 131-tab save, the longest frame on first opening fell from 5.27 to 1.65 seconds. All 131 events kept their original positions.

## 0.3.10 (2026-11-25)

- Fixed a Windows slowdown that persisted after visiting Subquests. All historical events remain selectable, and offscreen rows pause their artwork and badge updates. In a 131-tab save, repeated visits settled near 9 ms per frame. Opening the full catalog can still take about four seconds.
- Fixed a Windows quest-confirmation crash when a skill icon finished loading after the dialog closed. Also fixed a late roulette button update after leaving the field.
- Windows saves checkpoint preferences when the player exits. The launcher shows progress while checking shared game files and remembers completed checks across launches.

## 0.3.9 (2026-11-25)

- Windows reuses verified game resources from the imported library through hardlinks on the same volume. This covers fresh installs and existing Octo caches. Other volumes continue to use the local Bunker server.
- Rebuilt the Windows runtime with the filesystem code in the compiler kit and restored byte-for-byte builds of the Windows host objects.

## 0.3.8 (2026-11-25)

- Native Linux now opens the shared Bunker launcher for resource setup and plays story movies in the game.
- Windows and native Linux now remember custom server ports. The default Linux asset port is 8080 again.
- The desktop movement stick now starts in the lower-left corner. On Windows, picturebook timelines can finish when their director unloads.

## 0.3.7 (2026-11-24)

- Fixed the “Failed to connect” dialog when leaving an Anecdote mission panel on Windows. The back arrow now opens Notices. Closing Notices returns you to Special Missions.

## 0.3.6 (2026-11-24)

- Fixed a Windows crash when closing Mama's menu after the first Loadout tutorial. Closing the menu now returns to the field after saving the deck.

## 0.3.5 (2026-11-23)

- Build a native x86-64 Linux player in Bunker’s web builder. Choose **Linux** and select the original Global 3.7.1 ARM64 APK and `20240404193219.bin.e`. Both inputs stay on your device.
- Extract the downloaded TAR and run `./Play.sh`. The first launch verifies the versioned Linux runtime, prepares the game data and starts the bundled Bunker 1.12.23 server. Supply a resource dump or point the launcher at an existing imported library with `--assets`.
- Native Linux testing covered 2D and 3D movement and story battles. The Windows portable launcher and its update feed also report 0.3.5.

## 0.3.1 (2026-11-23)

- In the portable Windows player, open **Ctrl+B → Update and restart** and confirm once. The launcher closes the game, waits for Lunar Tear to finish saving, then verifies and installs the update. The same action works when only Lunar Tear is running.
- Cancelling leaves the session open. If the game cannot close, the launcher shows the error and lets you retry. Automatic updates wait until the launcher is idle.
- The updater builds in the launcher's existing WebView2 window. A separate Microsoft Edge browser installation is no longer required.
- To install this release from 0.3.0, use **Update and restart** with Lunar Tear stopped. Updates started during play are supported from 0.3.1 onward.

## 0.3.0 (2026-11-23)

- Hold Left Shift to walk or press Tab to toggle walking. Arrow keys also move the character. L3 toggles walking on a controller. R or Xbox X / PlayStation Square activates field auto-run when available. Mouse Back works alongside Esc.
- FSR uses native resolution for the Summons banner and other menu UI. The Windows renderer reduces OpenGL-to-Vulkan copying and handles startup and window resizing.
- Bunker’s **Support → Export logs** saves a diagnostic ZIP during play or setup. The Windows frame log records RAM, managed heap and per-adapter GPU memory alongside frame timings every five seconds, including when FSR is off.
- Windows builds include Bunker 1.12.23. Experimental native Linux player development is available in the source tree.

## 0.2.8 (2026-11-23)

- Verified keyboard movement in a 3D field after deployment and relaunch, and in a 2D storybook under GE-Proton. The repository includes the movement checker and steps to repeat both tests.
- Windows builds now include Bunker 1.12.22.

## 0.2.7 (2026-11-23)

- Fixed mouse pointer visibility and Ctrl+B input in borderless fullscreen. The game keeps the desktop resolution and restores its previous window size when you switch back to windowed mode.
- Added **Exclusive fullscreen** to **Display → Window mode**. It uses the selected display resolution and restores the desktop mode when you switch away or open Bunker.
- Display dropdowns follow the Bunker theme. In dark mode, unselected options use cream text on a dark background.

## 0.2.6 (2026-11-23)

- **Check for updates** now checks reincomp releases. **About** shows the Windows player version and the bundled Bunker version separately. The updater verifies the rebuilt player against the checksum in the tagged reincomp release.
- The right stick and DualSense touchpad move a visible cursor that fades when idle. Press the touchpad, Cross or Xbox A to tap at the cursor. Moving the mouse returns control to the system pointer.
- Bunker's Windows display settings include borderless fullscreen and restore the previous window size when returning to windowed mode.
- Windows builds include Bunker 1.12.21.

## 0.2.5 (2026-11-23)

- Fixed a loading stall at 40% when Windows temporarily locks Bunker's catalog. The asset converter now keeps running if Pod Programs fails to start. A Windows test with an empty converter cache reached 100% and resumed the saved story scene.
- Reduced the time to convert the first 800 prologue bundles from 2.57 to 2.03 seconds by preserving the original data in text-only bundles.
- Fixed a Proton startup failure when Unity took an address range needed by the game runtime. The portable EXE can stay selected as the Steam shortcut after deployment.
- Restored sound in cutscenes that have an audio track. Movie playback respects the launcher's mute setting.
- Kept picturebook story text inside the illustrated area on ultrawide screens.

To build the fixed Windows player with your own game files, follow the [portable build instructions](https://github.com/veritr1x/reincomp/blob/v0.2.5/BUILDING.md#build-the-portable-exe). The release downloads are the standalone launcher and the Windows recompiler toolchain.

## 0.2.4 (2026-11-23)

- Chapter 1 weapon memories now play their opening movie and continue into dialogue and movement. The story also advances when a video decoder is unavailable.
- The Windows launcher shows native setup controls when WebView2 is unavailable. First-run asset preparation works on older Wine versions.
- During play, **Ctrl+B → Options → Stop Lunar Tear** closes the game and server, then returns to the launcher. You can import a Bunker backup ZIP or an emulator's `game.db` and deploy again.
- Windows builds use Bunker 1.12.19.

## 0.2.3 (2026-11-22)

- Deck Builder now displays character portraits and equipment images in the Windows player.
- The Archive has a visible Close button in narrow and wide windows. Use it to return to the launcher.
- Windows builds now use Bunker 1.12.18.

## 0.2.2 (2026-11-22)

- The Windows game opens at its saved window size and fits the game view on the first frame. Deploy also handles installation folders with spaces.
- WASD moves the character in 2D and 3D scenes. The right stick moves the cursor, and Xbox A or PlayStation Cross taps at its position. Space, Xbox Y, or PlayStation Triangle activates Skip when the scene offers it.
- Ctrl+B, Xbox View (Select/Back), and PlayStation Options open the Bunker launcher. Press again to return to the game. Pod Programs keeps its Close button visible across desktop window sizes.
- Automatic Windows updates now finish when Edge hands the build to a child process. The updater also closes its private browser processes after the build.

## 0.2.1 (2026-11-21)

- The portable Windows player can update and restart from Bunker’s launcher.
  Enable automatic installation in Options, or use **Check for updates**.
  The updater reuses the installed APK and master data, verifies the rebuilt
  EXE, and keeps the existing saves, resources and settings.
- Fixed taps and clicks after resizing the game window. The embedded Unity
  player now recognizes its parent window’s focus and keeps each tap in the
  resized window’s coordinate system.
- Added space above **Close** in the game files dialog.

## 0.2.0 (2026-11-21)

- Fixed a Windows summon freeze between the second and third rewards of a ten-pull.

- Build the portable Windows player from the original Global APK and April
  2024 master data with `python build/portable.py`. The build regenerates the
  adapter tables from the APK and Unity 2019.4.29f1 player and symbols.
- Bunker's Windows launcher offers the four Android resource choices. Copy
  the extracted folder, use it in place, pick a 7z or ZIP, or paste an archive
  link. The launcher verifies the complete Android revision before Deploy.
- The Windows implementation includes Bunker's in-game pages, display
  settings, FSR 3.1, touch gestures, keyboard movement and controller input.

## 0.1.1 (2026-11-18)

Ctrl+B in the game opens the Bunker (Pod Programs) in a pane over the game.
The build downloads what serves its pages along with the rest, so a folder
built from your APK has it without further steps. It needs the Microsoft Edge
WebView2 Runtime, which Windows 11 has. Little of the Bunker is tested on a
PC yet.

## 2026-11-18 (after 0.1.0)

### The Bunker in the game
- New: Ctrl+B in the game window opens the Bunker's pages (Pod Programs) in
  a pane over the game, and closes it again; the pages' own Close closes it
  too. The game keeps running underneath. The pane is WebView2
  (`host/bunker_view.cpp`), loaded through `WebView2Loader.dll`; without the
  WebView2 Runtime, Ctrl+B does nothing and the game log says why.
- New: with a `pods/` folder beside it, the launcher starts the server with
  its control endpoint and Bunker's Pod Programs beside it, and tells the
  game where the pages are (`data/bunker-view.json`). The game does not wait
  for them.
- New: `build/make_pods.py` makes that folder: Python 3.12, the packages
  Pod Programs needs, Bunker's pages at the pinned release, and
  `WebView2Loader.dll`, with their license texts. `make_release.py` takes
  it with `--pods`.
- Checked in the game at the title screen: the pane opens and closes with
  Ctrl+B from the game and from inside the pane, the Pod Programs home page
  shows, and a backup made through the pages was written. Not checked:
  clicking through the pages in the pane, the pages' Close, and a save edit
  while playing.

- The build downloads that folder too, as the pods zip of the 0.1.1 release
  pinned in `release.lock.json`; `--pods` takes your own instead. The zip was
  checked against the released 1.12.13 server: its pages are served, and Deck
  Builder refuses a save nobody has played with a message.
- The pinned server is Bunker 1.12.13, whose Deck Builder no longer restarts
  the server over and over on a save nobody has played yet.

## 0.1.0 (2026-11-18)

The first release. It holds the launcher, `reincomp.exe`, and the recompiler's
toolchain for Windows (the lifter, its semantics and the instrumenter), and
nothing made from the game: the game executable is built on your PC from your
own APK with `python build/from_apk.py`. See README.md for what you need and
BUILDING.md for the steps. Windows x86-64 only; the game plays with sound at
about 35 to 45 fps, and can freeze during a loading pause.

## 2026-11-18

### Build from your own APK
- The build needs only the APK and clang: `python build/from_apk.py --apk
  <APK> --clang <clang.exe> --out <folder>`. It downloads the toolchain, the
  launcher and the files that ship beside the game from this project's
  release, and the server from Bunker's, each checked against a pinned hash
  (`release.lock.json`, `bunker.lock.json`). `--no-download` turns that off.
- New on the 0.1.0 release: the deps zip, with ANGLE, the Firebase and gRPC
  DLLs and the license texts of everything in them (gRPC and what it links,
  the MinGW-w64 and GCC runtimes, Firebase's third-party notices).
- New: `third_party/angle/` holds the three patches ANGLE is built with, the
  pins of its sources and the build's configuration.
- New: `python build/from_apk.py` goes from the game APK to a folder to play
  from, in one command. It recompiles the game's two libraries on your PC,
  builds the executable and assembles the folder.
- New: the pack of recompiled code is regenerated, not obtained. `game/` holds
  what describes the game without holding any of its code: where each
  recompiled function starts (about 608,000 addresses), three headers and the
  code patches. `recompiler/lift_all.py` lifts a whole library from them.
- New: the recompiler runs natively on Windows. No Linux or WSL is needed.
  `recompiler/windows/build_toolchain.py` builds the lifter (AArch64 only),
  its semantics and the instrumenter with LLVM 18 and MSVC.
- A pack is now only objects. The trace table is written from the address
  lists at build time, and the Remill, zlib and ANGLE headers are in
  `third_party/`.
- `build.py --compile-only` compiles the host layer with no pack.
- The toolchain builds with a Visual Studio newer than LLVM 18 (2022's current
  compiler tools), which otherwise refuse clang 18 in their headers.
- The pinned Remill revision is the one the working build was lifted with
  (3fd14f3, plus the indexed-fmul patch).

### Game
- In-app purchases: the four code patches the phone build applies to the
  purchase flow are applied before the code is recompiled
  (`game/patches.json`). Not tried in the shop yet.

### Launcher
- New: the first start imports the resource dump and the master data when
  they are next to `reincomp.exe`, with progress. It uses Bunker's own import
  (`bunker-server import`).
- New: `-export-save` and `-import-save` back up and restore the save, in
  Bunker's backup format: a save moves between a phone and the PC either way.
- The pinned server is Bunker 1.12.12, so a released server now works without
  `--unpinned-server`. 1.12.11 was the first with the import and save
  commands, but refused a save made by another version; 1.12.12 snapshots the
  save and updates it.

### CI
- New: every push compiles the host layer, builds the launcher and parses the
  Python tools. A tagged release builds the Windows toolchain and the launcher
  and attaches them.

### Sound
- New: the game has sound. Unity's audio (FMOD) plays through a native version
  of its Android audio device class, to the Windows sound device, at 44.1 kHz
  stereo. With no playback device the game runs on silently.
- The launcher plays sound by default; `-nosound` turns it off, as before.
- The JNI layer supports direct byte buffers, and threads the host starts can
  attach to the Java VM.
- An OpenSL ES provider (engine, output mix, buffer-queue players) is included
  for builds of the game that choose that output; this game does not use it.
- Added the libc and Android pieces the audio code asks for: `setpriority`,
  `strerror_r`, `__system_property_get` and Unity's phone-call listener.

### Recompiler
- New: `recompiler/tools/find_code_pointers.py` lists code reached only through
  pointers or indirect branches, and `find_resume_points.py` lists where
  execution resumes after an instruction the runtime emulates. Both write seeds
  for `lift_new_traces.py`.

### Build
- New: `build/add_traces.py` adds newly lifted functions to a pack, and
  `build/remove_traces.py` takes them out again.
- `build.py` rebuilds a file when its compiler command changes, not only when
  an included file does. Before, switching packs could leave stale objects.

## 2026-11-17

### Repository
- First commit of re[in]comp as its own repository: the recompiler, the
  runtime, the Windows host layer, the build and the launcher.

- The license names this project's own copyright holder. The first commit carried
  Lunar Tear's line by mistake; no Lunar Tear code is in this repository.

### Build
- New: `python build/build.py --pack <pack> --out <folder>` builds the game
  executable in one command. It compiles the host layer, links it with a pack
  of recompiled game objects and post-processes the result. Later builds
  recompile only the files that changed.
- New: `build/make_pack.py` collects a pack from an existing build, and
  `build/make_release.py` assembles the folder players unzip.

### Launcher
- New: `reincomp.exe` prepares the player's game APK on first start, starts
  the Lunar Tear server, starts the game, and stops the server when the game
  closes.
- The prepared APK is the same bytes on every machine, and the game accepts it.

### Game
- The game runs against a local Lunar Tear server, at up to 4K, with keyboard
  input.
- Known: about 40 fps in gameplay, long loading screens, a fixed 1280×720
  window.
