# Gamepad movement without a synthetic touch

Status: static trace from Global 3.7.1 (`global-metadata.dat` + `libil2cpp.so` in
`work/cursor/game-test/data`). It has not yet been checked at runtime.

## Today

`desktop-input.h` turns the left stick and D-pad into a floating-joystick finger (`movement`,
id `0x40000001`). That finger is returned through the hooked `Input.touchCount` and `GetTouch`.
The game's gesture system recognises it as a pan, and the pan moves the character. Walking
patches `ActorControllerWithGesturePan.RunPanLevel` (`SetDesktopWalkTurn`, `apply_walk`).

## How a pan becomes movement

```
touches -> Adam...Gesture.GesturePan  (global: Dark.Kernel.HumanInterfaceDevice.GetGesture(type))
             OnBeginPan / OnPanRecognizingLoop / OnEndPan
             -> fires _onBeginEvent / _onRecognizingEvent / _onEndEvent with _panData
                -> Dark.Animation.ActorControllerWithGesturePan.GestureOnBegin/OnRecognize/OnEnd
                     -> GetCalculatedInput(panData) -> _input, _inputDirection, _panLevel
                     -> DoControlActor()  (also run every Update)
```

`GesturePanData` (System.Object). The offsets below are for the instance in the ARM image:

| field | offset | meaning |
|---|---|---|
| ScreenPosition | 0x10 | current pointer, px |
| BeginScreenPosition | 0x18 | first contact, px |
| BeginPanPosition | 0x20 | pan origin, px |
| Direction | 0x28 | current − origin, **screen pixels, not normalised** |
| MaxDistance | 0x30 | |
| PanLevel | 0x34 | `ceil(|Direction| / cm→px(levelIntervalCentimeters))`, 0 at begin and end |
| PanMaxLevel | 0x38 | |

`ActorControllerWithGesturePan`:

| field | offset |
|---|---|
| `_gesture` (GesturePan) | 0x28 |
| `_input` (bool) | 0x30 |
| `_inputDirection` (Vector2) | 0x34 |
| `_prevInputDirection` | 0x3c |
| `_walkDirection` | 0x44 |
| `_panLevel` (int) | 0x4c |
| `_pause` (bool) | 0x50 (Update does nothing while set) |
| `_stateActor` | 0xc8 |

- `GestureOnBegin`: `_panLevel = 0`, `_inputDirection = panData.Direction`, then `UpdateCameraTransform`.
- `GestureOnRecognize`: `GetCalculatedInput` returns `panData.PanLevel` and `panData.Direction`. On a
  ladder or wall it projects the direction onto `ActorController.DirectionOfTraversal` and recomputes the level.
  Then `_input = 1`, `_panLevel = level`, `_inputDirection = dir` when non-zero, and `DoControlActor()`.
- `GestureOnEnd`: `_panLevel = 0`, `_input = 0`, the turn flags are cleared, and `_inputDirection` keeps the last direction.
- The direction is interpreted relative to the camera (`_cameraForward`, `_cameraRight`, refreshed by `UpdateCameraTransform`).

The 3D field, the Cage and the 2D storybook all move through this class, which is why
`RunPanLevel` already works in all three.

## Other listeners on the same `GesturePan`

Found by scanning every `BL` into the `GesturePan.Register*` methods:

- `Dark.View.HeadUpDisplay.SlidePad.SlidePadGestureSource`: the on-screen stick HUD.
- `Dark.View.HeadUpDisplay.Menu.AutoRunButtonAction`: listens for begin, probably to cancel auto run.
- `Adam...StateBehaviours.TransitionGesturePan`: state machines that change state on a pan.
- `Dark.Game.TurnBattle.TurnBattleGesturePanDetector`: pans during turn battles.

## Two ways to drive it from the stick

The code would run on the game thread: Bunker's `bunker_pad_frame` on Windows and Linux, and the
EventSystem hook on mobile.

**A. Call the actor controller directly (smallest change).** Keep one `GesturePanData` object,
created with `il2cpp_object_new` and `.ctor`. While the stick is held:
`Direction = stick * radius_px` and `PanLevel = walk ? 1 : level(radius)`, where
`radius_px` comes from `Adam.Framework.Core.Display.GetCentimetersToPixels`, so that run
thresholds match touch at any DPI. Call `GestureOnBegin` on the first frame, `GestureOnRecognize`
every frame, and `GestureOnEnd` on release. Climbing and camera-relative movement come for free.
The on-screen slide pad stays hidden, which suits a controller. The cost: auto-run cancelling and
`TransitionGesturePan` state machines no longer see the pan, so they would need their own calls.

**B. Fire the `GesturePan` itself (every listener stays in sync).** Call `OnBeginPan()` and
`OnEndPan()`; neither reads touches. They copy the begin positions from `_currentConditions`
(0x48) and dispatch through `_onBeginEvent` / `_onEndEvent` (0x10 / 0x18, a dictionary keyed by
delegate target, iterated through the key lists at 0x28 / 0x30). For recognise, write
`_panData` (0x68) `Direction` / `PanLevel` / `ScreenPosition` and invoke each delegate in
`_onRecognizingEvent`, because `OnPanRecognizingLoop` would re-read the touch conditions. This
keeps auto run, the HUD and state transitions consistent. The cost is that the dictionary has to
be walked by reflection.

Recommendation: start with A to prove the feel, since it is three calls. Then decide from a
playtest whether auto-run cancelling or any `TransitionGesturePan` needs B.

## Probe results (2026-12-18)

Option A was built as a probe. `build/native_player/desktop-move.h` exports `DesktopPadMove`,
and `desktop-input.h` calls it from the field when `REINCOMP_PAD_MOVE` is set. The probe ran in a
copy of the cursor test install (Cage field), with a scripted stick (`REINCOMP_PAD_MOVE_SCRIPT=1`)
standing in for a pad. Rebuild it with `python work/gamepad-move/build.py`. The logs are in
`work/gamepad-move/every-frame.log` and `change-only.log`.

- **Movement works with no touch at all.** Every direction moved and turned the character relative
  to the camera: right, up, a half-tilt left, a walking push down, and a diagonal. The camera
  followed, and the HUD faded as it does during touch play. No calls failed.
- **Levels:** with a 2 cm full-tilt radius, `GesturePan.GetPanLevel` gives 4 at full tilt (run),
  2 at 40% tilt (still `IsRun`), and walking capped at 1 (`IsRun` = 0). So walking is just level 1:
  the `RunPanLevel` patch is no longer needed for the stick.
- **Q1 answered:** `GestureOnRecognize` is needed only when the direction or level changes. A held
  `_input` keeps moving the character through `Update` (`change` mode moved the same as `every`).
- **Q2 (partly):** the Cage has no `TransitionGesturePan`, so nothing there missed the pan.
- **Q3 (partly):** calling `AutoRunButtonAction.OnMoveStart` on begin raised no exception. Whether it
  cancels a running Auto is still to be checked with Auto on.
- Not yet tested: a real pad (with the probe on, XInput and the DualSense feed the same call), ladders
  or climbing, a finger and the stick at the same time, and screens other than the field.

### Storybook and battle (same day)

The scripted stick now comes in at the gamepad level: the game side exports `DesktopPadScript`, and
the input side treats its output as a connected pad's left stick. So the field, battles and menus all
see it. It runs only while `game/movement-script.on` exists, so it can be switched on in the middle of
a run. The route was the prologue: AUTO in the Cage, then the door's "Enter story?", a 2D storybook,
then a real-time battle. The logs are `work/gamepad-move/storybook.log`, `battle.log` and
`battle-input.log`.

- **2D storybook:** the storybook uses the same `ActorControllerWithGesturePan`. Left and right ran
  and walked as in the field. The game's own side-scroll projection (`GetCalculatedInput` →
  `DirectionOfTraversal`) handles the rest. A diagonal keeps only its sideways part (level 4 → 3), and
  straight up or down gives level 0: the character turns but does not move, as a vertical finger drag
  would. No storybook-specific code is needed.
- **Real-time battle:** the probe stays out. There is no `ActorControllerWithGesturePan` in a battle,
  and `desktop-input.h` skips the call while `playing`. The stick drove the battle's existing movement
  finger (`combat.steer`), and the character moved and fought normally. The battle still shows the
  on-screen joystick graphic while the stick is used. Native battle movement would be a separate
  change on the real-time battle side.
- `screen` is read from the game only while a pad is connected. On the first frame after the scripted
  pad appeared it was still `Field` (screen=0, then 1 a frame later). That was harmless here, because
  no field controller exists in a battle, but the final version should not trust `screen` on the
  frame a pad connects.

### Native battle movement, turn-based battles, finger + stick, ladders

**Battles now take the stick natively too.** In both real-time and original turn-based battles,
movement is read from `Dark.Game.TurnBattle.TurnBattleGesturePanDetector`. It is a plain listener on
the same `GesturePan`. `GestureOnBegin` sets `_recognizing` (0x20) and copies `Direction` to 0x24;
`GestureOnRecognize` copies `Direction` and `PanLevel` (0x2c); `GestureOnEnd` clears the flag. The
battle reads it through `GetCurrentInputDirection` / `GetCurrentInputLevel`. `DesktopPadMove` now takes
`walk|2` in a battle (`playing`, or `screen==Battle` for turn-based). It then finds the active detector,
takes the level from its `_gesturePan`, and sends it begin, recognize and end in the same way.
`AutoRunButtonAction.OnMoveStart` is skipped there. In a real-time battle `combat.steer` still gets the
stick (dodge direction, walk), but no movement finger is made, so the on-screen joystick graphic no
longer appears.

| Check | Result (logs in `work/gamepad-move/`) |
| --- | --- |
| Real-time battle | Detector found; right, up and the diagonal at level 4, walk at level 1; the character moved and fought; 0 finger events (`battle-native.log`). |
| Turn-based battle (`data/server/real_time_battles.conf` set to `enabled=off`, quest entered with Skip Story) | Same detector, the same pans and levels; the character ran in every direction (`turn-based.log`). |
| Keyboard finger + stick, in the field and in battle | **Conflict found and fixed.** Before the fix the finger's pan overrode the stick's, and the finger's end also ended the stick's held pan, so the stick stalled until it moved. Now the stick yields while a movement finger (keyboard or a real touch) is down, and for 3 frames after; it begins again cleanly (`finger-field.log`: silent for frames 3667–3966, began at 3969). |
| Pad connect | **Glitch found and fixed.** `screen` is stale for about 2 frames after a pad connects, so one 2-frame movement finger slipped out in the turn-based battle. The stick is now held for the pad's first 3 connected frames. Not re-run after the fix. |
| Ladders and climbing | Traced, not played: no ladder within reach of this save. The climb decorators (`CheckUserInputIsPlayingClimbUp/Down`, `CheckClimbable`) read flags on the actor controller's state (`+0x160`), which the ordinary movement path sets. The stick enters through that same path (`GestureOnRecognize` → `DoControlActor`), like a finger, so no extra work is expected. |
| Real DualSense Edge | **Not tested.** The pad is paired over Bluetooth, but the player did not see it as connected in this run (the probe got no battle call). It was probably asleep, or hidden by HidHide or Steam Input. Someone needs to hold it and move the stick. |

Other notes:
- With the stick read through the input layer's dead zone, a 40% tilt comes out at about 24 px, which
  is level 1 (a walk), not level 2. The full-tilt radius (`REINCOMP_PAD_MOVE_CM`, default 2 cm) and the
  dead-zone remap will need tuning on a real pad.
- The scripted stick now runs at the gamepad level: `DesktopPadScript` in `GameAssembly.dll`, read by
  `desktop-input.h` as a connected pad's left stick while `game/movement-script.on` exists.

### Virtual pad (2026-12-19)

ViGEmBus 1.17 is installed and plugs a virtual Xbox 360 or DS4 pad, but on this Windows build
(26300) no report reaches XInput, DirectInput or raw HID (`work/gamepad-move/vpad.py`). Instead the
input layer reads a test pad from a file: with `REINCOMP_VIRTUAL_PAD=virtual-pad.txt`, XInput slot 0
is `lx ly buttons lt rt` from that file beside the player (missing or `off` = disconnected).
`work/gamepad-move/padpress.sh` (`padpress BUTTONS`, `padtrigger LT RT`) and `padgoto.py NAME`
(steers the focus to a named control from `pad-focus.log`) drive it; `visit.sh` (`visit NAME`) opens a
control and lists the next screen's controls. `PAD_FILE` and `PAD_GAME` point them at another install.
`launch.ps1 [-Install DIR]` restarts an install with the traces on. Probe builds also compile Bunker's
C modules with `BUNKER_PAD_TRACE` (its pad actions go to `bunker-pad.log`).

The player takes pad input only while its window is in front, unless `background_gamepad=on` is in
`data/pods/controller.conf`. With it on, the scripts work while other apps hold the foreground, and the
game keeps running at full speed (see below).

### Native UI navigation (`desktop-focus.h`)

The pad reaches the game's UI without the ring cursor or a synthetic tap. `DesktopPadFocus` in
`GameAssembly.dll` is called by the input layer each frame on menu screens, and on the field or in a
battle while something covers them:
- **Candidates.** Live `DarkButton`s, interactable UGUI `Selectable`s (`Slider` and subclasses such as
  `DarkSlider` as sliders), and `EventSystemGestureDetector`s smaller than 45% of the screen (most of
  the game's buttons, the field's Yes/No answers, list entries). Each must be frontmost at its centre
  (`desktop_skip::HitTest`, which also keeps out Bunker's own overlay). Left out: the HUD's icons that
  have faded out (an `Image` with a sprite at colour alpha 0, as the field's camera button under a
  question) and prompts whose `AccessIconAction._isVisible` is off.
- **D-pad** moves to the nearest control that way (distance², sideways part ×4), preferring controls
  within 45° of the direction. Without that, left from the Mom menu's Menu went up to the header's
  Notices button, 65 px left but 141 px higher. Outside the cone only when nothing is in it (the battle
  menu's Quit, below and between its two upper buttons). At the end of a list it
  scrolls that list's own `ScrollRect` or `DarkScrollRect` (0 is the top of a `DarkScrollRect`) by
  about 4/5 of a view, and stays in the list until it is at its end. On a slider, left and right step it
  (whole steps for ranges of 2–40, such as the 0–10 volumes).
- **A** presses the focused control through its own handler: `DarkButton.OnTap` (`OnLongTap` after
  500 ms), `OnPointerClick` for a `Selectable`, `OnPointerDown`/`OnPointerUp` for a gesture detector.
  With nothing focused, A on the title calls `TitleScreen.OnTapTitle()`. When no control is on screen,
  A taps the full-screen tap layer frontmost at the centre ("Mama's News" `tap_skip_area`), but never the
  field's own drag area (`detector`). Elsewhere it goes on to Bunker's confirm (dialog OK, the field's
  prompt) as before.
- **B** on a page presses its header's `back_button` natively; some pages (the Menu screen) ignore the
  Android back key. With a dialog over the page the arrow is covered, and Bunker's back closes the dialog.
- **When it runs.** Menu screens always. On the field: when the walk is paused or has no controller
  (the title); when the field's own drag area (the full-screen detector named `detector`) is not frontmost
  at 3 of 5 points (the Mom menu, pages, dialogs, or another full-screen catcher such as the News's
  `tap_skip_area`); or while a field question (`VariableChoicesParameter`) stands idle (`StateType` 3). A battle
  only while a dialog is open (the dialog managers' `_dialogs`): the real-time battle menu does not stop
  `Time.timeScale` or set the game-flow pause.
- `REINCOMP_PAD_FOCUS_TRACE=1` logs the candidates, focus moves, presses and scrolls to `pad-focus.log`.

| Screen | Result (virtual pad, `pad-focus-final.log`) |
| --- | --- |
| Title | A starts the game (`OnTapTitle`). |
| Resume dialog, loading tips | Quit and Continue focusable; plain A continues (Bunker). Tip arrows focusable. |
| Field | D-pad walks; Start opens the Mom menu; X auto-runs to the door; A takes the prompt. |
| "Enter story?" question | No, Yes and the Skip Story toggle; A toggles and answers; B dismisses, then the D-pad walks again. |
| Mom menu | All seven entries, the banner and the header buttons; A opens Menu and Summons; locked entries do nothing (as with a mouse). |
| Menu page | All nine buttons, header, footer tabs; LB/RB switch tabs (LB from Menu → Summons); B → Top via the back arrow. |
| Settings, Audio | Buttons, toggles, +/−, sliders stepped by left/right; B closes each dialog. |
| Profile, Help, Information, Gift Box | All controls listed and opened; Help's list scrolls natively. Notices showed only Close (empty list offline). Information's links were not pressed (they open a browser). |
| Summons | Footer, draw buttons, arrows, banner list; the banner list scrolls natively and focus walks into it. |
| Picture-book story | Stick walks; A takes each "!" prompt in turn. |
| Battle menu (real-time) | Start opens it; D-pad reaches Game Settings, Audio, Quit, Back; A on Back and B both close it. |
| Battle menu (turn-based) | The same four buttons; A on Back closes it. |
| Story scene (2D) | Y opens the game's "Confirm Skip" dialog with SKIP faded or showing; Y again over the dialog does nothing; B closes it and the story goes on; OK skips to the battle. |
| Mama's News (login) | A advances each page through its tap layer; Y skips (`MomPromotionContentPlayer`). |
| Anniversary movie | Y presses the movie's close button; A on OK skips. |

Level-349 save (`work/userdump/install`, probe DLLs swapped in for the test, then restored):

| Screen | Result |
| --- | --- |
| Mom menu | All eight entries, the banner, campaign badges, header. |
| Loadout | Deck List, Placement, Display, Remove All, Auto, 3D, three slots and their portraits, Quests/Arena/Subjugation tabs, deck name, deck arrows, back, header, footer; a slot opens its character page (companion, debris, memoirs, presets). |
| Enhance | Characters, Exalt, Companions, List/Sell, Mythic Slab, Weapons, Memoirs. |
| Quests | Main, Event, Character, Subjugation, Arena, Portal Cage, Search. |
| Map | Girl, Sun/Moon and People/World tabs; the seven chapter rows; the map point; the list icon; Unlock Cond. |
| Library | Seven side tabs, three route tabs, story rows; the list scrolls natively and focus follows into the new rows. |

### Button sweep (virtual pad, real-time battles on)

| Button | Field | Battle | Menus |
| --- | --- | --- | --- |
| A | prompt / focus press | dialog confirm | focus press |
| B | back (Mom menu → field) | dodge; closes battle menu | back / page arrow |
| X | auto run (ran to the door) | attack | — |
| Y | skip: story scene, movie, News | skill 2 | — |
| LB / RB | — | ally switch (combat module) | previous / next tab |
| LT / RT | — | companion (none here) / own skill | — |
| L3 / R3 | walk toggle / — | — / target | — |
| Start | Mom menu | battle menu | — |
| D-pad | walks; focus under overlays | up: auto, right: speed; focus in menus | focus |

Resolved on 2026-12-19:
- **Y in a story.** The scene SKIP is `Dark.View.HeadUpDisplay.Mission.RecollectionMenuAction`. A tap in its
  corner (a double tap during a cut-in) only brings the button back, and `OnTapMenuButton` opens
  `CalculatorSkipDialog.ShowSkipDialogAsync`. `_isEnabled` means only "showing right now" (a timer clears it);
  the HUD layer's switch is `_masterEnabled` (`In`/`Out`). Y (`desktop-skip.h`) calls `OnTapMenuButton` when
  no other skip button matched, the layer is in, `KernelGameplay.InvisibleSkipButton` is off and no dialog is
  open. In the Cage, Y finds no layer in and does nothing.
- **The ring.** These test installs have `ring_fade=hidden` in `controller.conf`, so no ring is drawn there.
- **Auto-run and the stick** (question 3 below): `AutoRunButtonAction.OnMoveStart` on the stick's begin
  cancels auto-run as a finger does. After X, a 0.4 s push stopped the run before the door.
- **Pad connect** (re-run in a turn-based battle): plugging in with the stick pushed made no movement
  finger, and the battle's native pan began. The 3-frame hold now applies only with `REINCOMP_PAD_MOVE`;
  without it the stick is always the movement finger and the hold only delayed it (the input unit test
  caught that).
- **Turn-based battle menu**: focus works there (table above).
- **Locked screens**: played in the level-349 save (table above).
- **Background play.** With `background_gamepad=on` the pad worked behind other windows, but the game ran
  at about 3 fps there: Unity's `Application.runInBackground` was off, so the player ticked only on window
  messages and short presses fell between frames (7 of 10 arrived). The setting now also turns
  `runInBackground` on (`native-frame-log.h`; off again restores the game's own value). Behind the Claude
  app it ran at 60 fps (597 frames in 10 s), and 10 of 10 presses arrived.
- **Settings reader.** `controller.conf` was read through a single 4 KB buffer, and a custom pointer image is
  one line of about 70 KB, so any setting after it was lost. The reader now takes the whole file; a
  `background_gamepad=on` line at the end of a 72 KB file took effect.

Still open:
- A real DualSense or Xbox pad (none was awake for these runs).
- An actual ladder (none within reach of either save).
- Information's links and Notices' entries (offline: empty) were not pressed.
- The level-349 save played through its daily login bonus, News and anniversary movie in these runs.

## Every player (2026-12-19)

The native work (D-pad focus with A and B through the game's own handlers, Y's story skip, native stick
movement, background play and the whole-file settings reader) now runs on Windows, Linux, Android and
iOS from one copy of the code:
- `build/native_player/pad-native.h`: the rules the Windows input layer used inline (menus, D-pad repeat
  at 360 ms then 110 ms, A and B ownership, parking the ring, the 3-frame hold when a pad connects, field
  and battle movement, the D-pad walking on the field, 2 quiet frames after a finger) as a
  platform-free `Router`. Windows (`desktop-input.h`), Linux (`play_controller.h`) and the phones
  (`mobile-pad.h`) all call it.
- `build/native_player/pad-native-game.h`: compiles `desktop-skip.h`, `desktop-move.h` and
  `desktop-focus.h` for players that reach IL2CPP through a resolver (Linux, Android, iOS). Linux links it
  through `build/linux_player/pad_native.cpp`.
- `build/native_player/mobile-pad.h`: the phones' hand-over. Android's `PadInput.java` (UI thread) and
  iOS's `LunarPad.m` post the pad and get back which buttons the game side owns and where to park the
  ring. The game side runs on Unity's thread from `real_time_frame()`. `build/prepare_mobile_mods.py`
  (`add_native_pad`) installs it, and it can be rerun on an integrated tree.
- Y's story skip is also in Bunker's shared controller core (`mod_player.py` `add_story_skip`), so every
  player's Y presses the Recollection menu's skip when Bunker's own skip has nothing to press.
- Native movement is a Controller page setting on every player ("Native gamepad movement",
  `native_movement=on` in `controller.conf`, off by default; `REINCOMP_PAD_MOVE` still overrides it on
  the desktop). On the phones it applies to the field only: real-time battles there still steer with the
  movement finger.
- Gesture presses use pointer id 0 off Windows. On Android, A on a Gesture control (Missions' Close, its
  tabs, Receive) called `OnPointerDown`/`OnPointerUp` without error, but nothing happened while the
  pointer had a new `PointerEventData`'s id, -1 (the mouse). With id 0 (a finger) it works. The Windows
  player keeps -1, which its sweep tested. The Linux player reports touch support, so it uses 0 too
  (untested there).

Tested:
- Windows: unit tests; the rebuilt probe DLLs in the game (title focus; Resume dialog by D-pad and A;
  stick movement turned on by `native_movement=on` alone).
- Linux: `test_play_controller` (with a native case), `linux-input`, and the shim built with `-Werror`.
  A full Linux player build was not run.
- Android: an APK built in Docker (the NDK compile with `-Werror`), on BlueStacks Pie64. A test build
  (`-DREINCOMP_PAD_PROBE`) reads a pad from `debug.reincomp.vpad` ("buttons x y"), since adb cannot fake
  a controller that `PadInput` accepts. On Missions, the D-pad moved the focus between the tabs, the
  Receive and Try buttons and Close, and scrolled the list at its ends; the ring parked on each control; A
  switched to Challenge and pressed Close.
- Not tested: B on the phones (the probe drives only the game side, and B there falls back to Java's back
  when the screen has no back button); native movement on a phone (BlueStacks has no root to write
  `controller.conf`); the Java and Objective-C hand-over with a real controller; iOS at all (no Mac).
  The iOS patch was only checked to apply.

## Open questions for the runtime probe

1. Is `GestureOnRecognize` needed every frame, or does a held `_input` keep moving through `Update`?
2. Which scenes use `TransitionGesturePan`, and what do their transitions do?
3. Does `AutoRunButtonAction`'s begin handler cancel auto run? Yes: calling it on stick begin cancels a
   running auto-run, as a finger does (2026-12-19).
4. Should the stick be blocked while a real finger is panning? It probably should, so that the last input wins.

## Reproducing the trace

The helper scripts are in the session scratchpad, and they reuse `ArmImage` from
`build/native_player/generate_abi.py`:
- `dump_types.py METADATA LIBIL2CPP REGEX [--fields]` prints classes with their fields, methods and ARM addresses.
- `annotate.py` labels `llvm-objdump` output with method names.
- `callers.py LIB ADDR...` finds every `BL` into the given methods.
