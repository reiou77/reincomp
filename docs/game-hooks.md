# Field controls and overlays

A portable ZIP can run one `gameProgram` while the player controls a field actor. It uses the same interpreter on Windows, Linux, Android, iOS and Apple silicon Macs running the iOS app. Install an updated player and pack manager together. On shared servers the host publishes one pack, each device approves the download, and each player runs a separate instance locally.

## Try the sample

With Python 3.11+, the mod kit dependencies, Clang and wasm-ld on PATH, run this from the root of the checkout or creator kit.

```sh
python build/native_player/tests/run_game_hooks.py --sample field-controls.zip
```

Import the ZIP in **Mods → External mods**, enable it and choose **Apply changes**. Walk into a playable field. Hold **LB + Up** on the controller or **Q + W** on a keyboard. On a phone, hold **Hold LB** and **Forward** with two fingers. The guest requests movement toward world +Z. Release either control to stop its movement. Disable the pack and apply to remove it. The controls share physical input with the game, so consider existing shortcuts when picking combinations.

## Write a pack

Start with [game_example.cpp](../sdk/field/game_example.cpp) and [game.h](../sdk/field/game.h). The sample builder defines `CONTROLS_ONLY` to omit the actor-specific buttons. For animation and costume controls, omit that define and provide the assets in the manifest. The following names belong to the automated test scene. Replace them with exact, case-sensitive names from the target game edition.

```json
{
  "api": 1,
  "id": "field-actions",
  "name": "Field actions",
  "version": "1",
  "author": "Example",
  "gameProgram": {
    "file": "controls.wasm",
    "abi": 2,
    "actor": "hero",
    "animations": [{"clip": "wave", "state": "idle"}],
    "costumes": [{"parts": [{"source": "body", "target": "coat", "mode": "variant"}]}],
    "images": ["badge.png"]
  }
}
```

Put the manifest and `badge.png` in `actions/`. Build the guest and check the archive against all four importers.

```sh
clang++ --target=wasm32 -std=c++17 -ffreestanding -fno-exceptions -fno-rtti -nostdlib -O2 -Wl,--no-entry,--export=field,--export-memory,--max-memory=1048576,--strip-all sdk/field/game_example.cpp -o actions/controls.wasm
python build/mod_pack.py actions -o actions.zip
```

### Clips from the pack

A pack can ship its own animation clips. Put them in one UnityFS bundle per player, list each bundle under `clipBundle` by player, and mark each clip that comes from it with `"pack": true`. A clip without the mark still resolves among the game's loaded assets.

```json
"gameProgram": {
  "file": "controls.wasm",
  "actor": "hero",
  "animations": [{"clip": "dash", "state": "run", "pack": true}],
  "clipBundle": {"android": "clips-android.bundle", "ios": "clips-ios.bundle",
                 "windows": "clips-windows.bundle", "linux": "clips-linux.bundle"}
}
```

Build each bundle for its player's Unity build target (13 for Android, 9 for iOS and the Mac, 19 for Windows, 24 for Linux, as for field materials) with stored or LZ4 blocks, at most 16 MiB. The importer refuses a phone bundle built for the other phone. The clip name is the asset name `AssetBundle.LoadAsset` finds in the bundle. Give pack clips and the bundle names the game does not use: a loaded pack clip also counts in the lookup of the game's clips, where a duplicate name fails closed. When applied, the manager copies this player's bundle into `game-v1.bin`. The host loads it from memory when the actor attaches, keeps it loaded while the pack is applied, and loads it or its clips again after a map load unloads them. Disabling or changing the pack unloads the bundle with its clips. A player without a bundle in `clipBundle` runs the program and reports its pack clips as unavailable. Guests of a shared server do not accept a program with pack clips yet, so use them on a local player.

For a general-purpose script, use only `{"file":"controls.wasm"}` as the value of `gameProgram` and return zero for both asset selections. An actor filter is required when either asset list is present. Only one active pack may own the game program. A separate `cameraProgram` may run alongside it.

## Frame interface

Export a bounded memory and `field(i32) -> i32`. The host calls `field(0)` for the input offset, `field(1)` for the unused motion bank and `field(2)` for the output offset. Use the fixed-width little-endian structures in the header. Each frame copies 152 bytes in and 928 bytes out. The ABI tag is `RGH2`, and the manifest declares it with `"abi": 2`. A pack without `abi` keeps the original `RGH1` frame of 144 bytes in and 864 out, with no speed, images, HUD layout or swap, and runs unchanged. Build its guest with `-DREINCOMP_GAME_V1`. Declare `"abi": 3` and build with `-DREINCOMP_GAME_V3` for the `RGH3` frame, which adds the controller's sticks and triggers: 176 bytes in, and the same 928 bytes out. `"abi": 4` with `-DREINCOMP_GAME_V4` is the `RGH4` frame, which adds the controller layout: 436 bytes in and 1276 out. A player older than the declared version refuses the pack: its pack manager rejects the manifest, and its game hook logs "Unsupported game hook version" and stays off. Modules have no imports or start function, a 512 KiB file limit, a 16 MiB memory limit and an interpreter fuel limit per frame.

- **Input** includes the scene, actor ID, position, direction, movement level and capacity, elapsed seconds, button edges, pointer position, current selections and capability bits. The first frame after attach sets `first`. A temporary diagnostic widget can display the actor ID from `Input.actor`. Filter any angle brackets before displaying text.
- **Movement** uses the actor's own Move and Stop calls. Set `drive` to `Drive::Move`, give a nonzero horizontal vector with each component between −1 and 1, and request level 1–3. The host normalizes direction and limits speed to the actor's capacity. `Drive::Stop` requests a stop. `Drive::Stock` releases control after stopping a previously scripted move.
- **Animation** selects one of at most 64 clips by one-based index, loaded by the game or shipped in the pack. Specify a state to replace its animation temporarily. Omit the state for a one-shot in a free slot. Return to zero to clear the selection or retrigger a clip. The example toggles the first slot on **LB + Y**.
- **Costume** selects one of at most eight outfits by one-based index. Zero restores the original. Each outfit has one to eight distinct source and target pairs. The example toggles the first outfit on **LB + X**. **B** resets both selections.
- **Speed** sets the actor's movement speed in meters per second, up to 15, through the actor's own SetMoveSpeed. It applies while the actor moves, from `Drive::Move` or from the player's own stick, and keeps the direction of the playing clip's root motion. Zero, a stop, release or removal returns to the clip's own speed through ResetMoveSpeed. Drop the speed as soon as the stick is released, or the actor slides through its stop. Fast movement can pass thin walls. Check the Speed capability. The example runs at 7.5 m/s while **RB** is held.
- **Images** lists up to 16 PNG files in `images`, each at most 512 × 512 pixels and 256 KiB, together at most 1 MiB and one megapixel. A widget's one-based `image` draws that file over its background color and under its label, stretched to the rectangle. Every player draws them with Unity's RawImage. Where the Image capability is missing or a file cannot be decoded, the widget shows its color and label, and the Image bit of `unavailable` is set on the next frame, so give image buttons a label too. Set the color's alpha to zero to show only the image.
- **HUD layout** lets a touch layout make room in the game's own field HUD. `hud` holds one entry per element: `MamaButton` is the Mama menu button and `AccessButton` is the touch interact button beside it. The marker over things to use in the world is not an element and always stays. `Placement::Hide` makes the element invisible and lets touches through it. `Placement::Offset` moves it by `x` and `y` fractions of the screen's width and height, each between −1 and 1, positive right and up. `Placement::Stock` hands it back. The host applies the entry on every frame while the program asks. When the game places the element again, the offset starts from the new place. Check the HudLayout capability. The example toggles hiding the interact button and raising the Mama button on **LB + Down**.
- **Swap** plays the field as another character in place. Set `swap` to a costume id from the game's master data (`EntityMCostume`), or to `swapActor | ActorId` for a character the master data has as an actor but not as a costume, such as one a server adds. The host asks only when the value is nonzero and differs from the previous frame's, so return to zero before asking for the same costume again. The game's own actor factory makes that costume's actor, the same way story maps place actors, and `ReplaceCurrentUserActor` hands it the player role. The new character takes the position and facing of the one it replaces, uses its own field animator controller and keeps Mama, the navigator, following at her usual offset. Every other actor the swap made in the scene is switched off. `Input.swap` names the costume of the latest request and `Input.swapState` reports `Working`, then `Done` or `Failed`; `Unknown` means the master data has no playable actor (ActorId 1000000 to 1999999 with an asset) for that id. Only one swap runs at a time: a request made while one is `Working` is refused and not queued. A swap waits while the game blocks play or runs an event, and fails after 10 seconds or on a scene change. Ownership is not checked and nothing is saved: the next sign-in shows the character the server holds. Check the Swap capability. A program with an `actor` filter stops once the player is another actor, so leave `actor` unset in a swap menu.
- **Buttons** expose `held`, `pressed` and `released` masks. `chord(LB | X)` fires once when the last required button goes down. The logical buttons are A, B, X, Y, LB, RB and four directions. On desktop the defaults are Enter or E, Escape, R, Space, Q, F and arrows or WASD. Touch contributes a Touch bit and up to two simultaneous widget hits.
- **Controller** needs `"abi": 3`. `leftX`, `leftY`, `rightX` and `rightY` run from -1 to 1, positive right and up, with the player's dead zone already removed. `leftTrigger` and `rightTrigger` run from 0 to 1. LT, RT, LS and RS join the logical buttons: the triggers press at half a pull and release below a quarter, and LS and RS are the stick clicks. A widget may name any of the four. The `Pad` capability is set while a controller is connected. In `RGH3` the values are read only: the player's own controls still act on the same stick, trigger or button. `Input.directionX` and `directionZ` remain the actor's direction in the world.
- **Controller layout** needs `"abi": 4`. It lets a program take buttons for itself and move any of Bunker's controller actions to any button. `Input.held` also has `View`, `Start` and `TouchpadClick`. While the program maps `PadWalking`, every bit in it is the physical button, whatever the layout; on phones, a program that leaves walking unmapped reads them through the player's own bindings, as before. See [Controller layout](#controller-layout).
- **Overlay** supports eight rectangles, centered in a 1280 × 720 area with positive Y upward. The area scales uniformly to fit the display. Keep rectangles inside that area, 24–880 units wide and 24–180 high. Colors use RGBA with alpha in the low byte. Labels are UTF-8 in an 80-byte buffer, so up to 79 bytes plus a terminating zero (about 26 Japanese characters). The player rejects the whole output for invalid or overlong UTF-8, surrogates, control characters, angle brackets, bidirectional controls and zero-width characters. Whether a character is drawn depends on the game's font. A hit sets bit `FirstWidget << index` for the topmost previous-frame widget and optionally one logical button. All indexing here starts at zero.

## Controller layout

An `RGH4` program writes `Output.pad`, a `PadLayout`, on every frame. `map[context][button]` is the job Bunker gives a button in one of four contexts: `PadWalking` (the field while the program runs on it), `PadBattle`, `PadMenus` and `PadRealTime`. A job is named by the button that does it out of the box, so `PadA` is confirm or tap, `PadB` is back, `PadY` is skip and `PadView` opens Bunker. `PadNone` leaves the button to the program. Buttons are named by position: `PadA` is Cross on a PlayStation pad and `PadB` is Circle.

```cpp
command.pad=PadLayout{};
// Circle confirms and Cross goes back, in menus, popups and conversations.
command.pad.set(PadMenus,PadA,PadB);
command.pad.set(PadMenus,PadB,PadA);
// On the field Cross is the program's, and Circle talks and examines.
command.pad.set(PadWalking,PadA,PadNone);
command.pad.set(PadWalking,PadB,PadA);
command.pad.sticks=PadRightStick;  // Bunker leaves the right stick alone
```

- A context whose bit is clear in `maps` keeps the player's own layout, including the bindings from **Pod Programs → Controller**. A mapped context replaces those bindings; `set` starts from Bunker's defaults. Keyboard bindings are unchanged.
- The field counts as `PadMenus` while a menu, question, dialog or conversation is over it, and while the program is not running there.
- A button held while its layout changes does nothing until it is released.
- `chords[context]`, set with `chord(context, first, second, job)`, makes two physical buttons share a third job. Each then does its own job once, when it is released; pressing both does `job` for as long as both are down, and neither of theirs. A program does not run in battle, so this is how a battle gets a chord. A `job` of `PadNone` leaves both buttons acting on press. For weapon skills on L1 and R1 that fire on release, and both together the character skill:

  ```cpp
  command.pad.set(PadBattle,PadLB,PadX);   // weapon skill 1
  command.pad.set(PadBattle,PadRB,PadY);   // weapon skill 2
  command.pad.chord(PadBattle,PadLB,PadRB,PadRT);
  command.pad.set(PadBattle,PadDown,PadLT); // companion skills: L1, R1 or both then pick one
  ```

- `Input.covered` is 1 while a question, dialog or menu lies over the field, so a program can leave the D-pad and other buttons to it. The player sees this from the field's pause flag, what lies on top at five points of the screen, and an unanswered choice; the program's own widgets do not count. A conversation that sets none of these is not reported. The answer may be up to 100 ms old.
- If a mapped context gives no button `PadView`, the View button keeps it, so Bunker can always be opened.
- `sticks` takes a stick from Bunker while the field is walked. The program still reads it. Sticks cannot be moved to other jobs.
- The layout holds until the program writes another one, also while it is not running, and is saved beside the pack for the next start. A removed or failing pack gives every button back.
- A program's memory is discarded when the player leaves the field. Keep its settings in `pad.store` (256 bytes); `Input.store` returns them.
- Build an `RGH4` guest with `-mbulk-memory`. Newer Clang turns it on by default; without it, clearing a `PadLayout` becomes calls to `memset` and `memcpy`, which a guest does not have.
- Inside the Bunker pane the usual controls apply. Pressing both sticks still switches the free camera where it is enabled, and the camera has its own bindings.

## Visual compatibility and cleanup

Each costume source is the transform name of a skinned renderer on the current actor. A **variant** target names another renderer on the same model with an active GameObject. The host hides the source and shows the target. **materials** uses a unique, loaded donor mesh name and requires the same material slot count. **mesh** additionally requires matching bone names in order and the player's bone API. Check the MeshSwap capability before offering it. All parts are checked before changing the model.

Clip and donor names must resolve uniquely among loaded resources, except clips marked `pack`, which resolve in the pack's bundle and stay cached while it is loaded. Resolution is cached per actor attachment, including misses. Clear the selection and reattach after loading new assets. Missing assets or incompatible rigs set the Animation or Costume bit of `unavailable` on the next frame. The pack cannot ask the host to download an outfit, equip items or change inventory. A swap changes only which actor plays the field; it loads that actor's assets through the game's own factory.

The host releases movement, returns a set speed to the game, gives the game's HUD elements back, restores visuals, closes the overlay and discards guest state on focus loss, blocked gameplay, actor or scene changes, and removal. A finished swap is such an actor change: the program starts again on the new character and reads the outcome from `Input.swapState`. A swap still working when the program is removed or fails is dropped: the character on screen stays, and an actor it made is switched off, also if it finishes loading later. A trap, invalid command or fuel exhaustion disables the program until the file changes or the player restarts.

## Test the native adapter

Build the host's Rust static library with Cargo. On Windows use the GNU target and MinGW. Pass its path to the same builder, for example on Linux with GCC.

```sh
cargo build --manifest-path host/field_vm/Cargo.toml --locked --release
python build/native_player/tests/run_game_hooks.py --vm host/field_vm/target/release/libreincomp_field.a
```

The test uses the real interpreter with simulated Unity objects and runs both desktop and handheld code paths. Before distributing an actor-specific pack, check physical controls, overlay placement, the exact clips and renderers, and restoration after menus or scene changes on each intended game edition.
