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

For a general-purpose script, use only `{"file":"controls.wasm"}` as the value of `gameProgram` and return zero for both asset selections. An actor filter is required when either asset list is present. Only one active pack may own the game program. A separate `cameraProgram` may run alongside it.

## Frame interface

Export a bounded memory and `field(i32) -> i32`. The host calls `field(0)` for the input offset, `field(1)` for the unused motion bank and `field(2)` for the output offset. Use the fixed-width little-endian structures in the header. Each frame copies 152 bytes in and 904 bytes out. The ABI tag is `RGH2`, and the manifest declares it with `"abi": 2`. A pack without `abi` keeps the original `RGH1` frame of 144 bytes in and 864 out, with no speed, images or swap, and runs unchanged. Build its guest with `-DREINCOMP_GAME_V1`. A player older than `RGH2` refuses an `abi` 2 pack: its pack manager rejects the manifest, and its game hook logs "Unsupported game hook version" and stays off. Modules have no imports or start function, a 512 KiB file limit, a 16 MiB memory limit and an interpreter fuel limit per frame.

- **Input** includes the scene, actor ID, position, direction, movement level and capacity, elapsed seconds, button edges, pointer position, current selections and capability bits. The first frame after attach sets `first`. A temporary diagnostic widget can display the actor ID from `Input.actor`. Filter any angle brackets before displaying text.
- **Movement** uses the actor's own Move and Stop calls. Set `drive` to `Drive::Move`, give a nonzero horizontal vector with each component between −1 and 1, and request level 1–3. The host normalizes direction and limits speed to the actor's capacity. `Drive::Stop` requests a stop. `Drive::Stock` releases control after stopping a previously scripted move.
- **Animation** selects one of at most 16 loaded clips by one-based index. Specify a state to replace its animation temporarily. Omit the state for a one-shot in a free slot. Return to zero to clear the selection or retrigger a clip. The example toggles the first slot on **LB + Y**.
- **Costume** selects one of at most eight outfits by one-based index. Zero restores the original. Each outfit has one to eight distinct source and target pairs. The example toggles the first outfit on **LB + X**. **B** resets both selections.
- **Speed** sets the actor's movement speed in meters per second, up to 15, through the actor's own SetMoveSpeed. It applies while the actor moves, from `Drive::Move` or from the player's own stick, and keeps the direction of the playing clip's root motion. Zero, a stop, release or removal returns to the clip's own speed through ResetMoveSpeed. Drop the speed as soon as the stick is released, or the actor slides through its stop. Fast movement can pass thin walls. Check the Speed capability. The example runs at 7.5 m/s while **RB** is held.
- **Images** lists up to 16 PNG files in `images`, each at most 512 × 512 pixels and 256 KiB, together at most 1 MiB and one megapixel. A widget's one-based `image` draws that file over its background color and under its label, stretched to the rectangle. Every player draws them with Unity's RawImage. Where the Image capability is missing or a file cannot be decoded, the widget shows its color and label, and the Image bit of `unavailable` is set on the next frame, so give image buttons a label too. Set the color's alpha to zero to show only the image.
- **Swap** plays the field as another character in place. Set `swap` to a costume id from the game's master data (`EntityMCostume`), or to `swapActor | ActorId` for a character the master data has as an actor but not as a costume, such as one a server adds. The host asks only when the value is nonzero and differs from the previous frame's, so return to zero before asking for the same costume again. The game's own actor factory makes that costume's actor, the same way story maps place actors, and `ReplaceCurrentUserActor` hands it the player role. The new character takes the position and facing of the one it replaces, uses its own field animator controller and keeps Mama, the navigator, following at her usual offset. Every other actor the swap made in the scene is switched off. `Input.swap` names the costume of the latest request and `Input.swapState` reports `Working`, then `Done` or `Failed`; `Unknown` means the master data has no playable actor (ActorId 1000000 to 1999999 with an asset) for that id. Only one swap runs at a time: a request made while one is `Working` is refused and not queued. A swap waits while the game blocks play or runs an event, and fails after 10 seconds or on a scene change. Ownership is not checked and nothing is saved: the next sign-in shows the character the server holds. Check the Swap capability. A program with an `actor` filter stops once the player is another actor, so leave `actor` unset in a swap menu.
- **Buttons** expose `held`, `pressed` and `released` masks. `chord(LB | X)` fires once when the last required button goes down. The logical buttons are A, B, X, Y, LB, RB and four directions. On desktop the defaults are Enter or E, Escape, R, Space, Q, F and arrows or WASD. Touch contributes a Touch bit and up to two simultaneous widget hits.
- **Overlay** supports eight rectangles, centered in a 1280 × 720 area with positive Y upward. The area scales uniformly to fit the display. Keep rectangles inside that area, 24–880 units wide and 24–180 high. Colors use RGBA with alpha in the low byte. Labels allow 79 printable ASCII characters excluding angle brackets plus a terminating zero. A hit sets bit `FirstWidget << index` for the topmost previous-frame widget and optionally one logical button. All indexing here starts at zero.

## Visual compatibility and cleanup

Each costume source is the transform name of a skinned renderer on the current actor. A **variant** target names another renderer on the same model with an active GameObject. The host hides the source and shows the target. **materials** uses a unique, loaded donor mesh name and requires the same material slot count. **mesh** additionally requires matching bone names in order and the player's bone API. Check the MeshSwap capability before offering it. All parts are checked before changing the model.

Clip and donor names must resolve uniquely among loaded resources. Resolution is cached per actor attachment, including misses. Clear the selection and reattach after loading new assets. Missing assets or incompatible rigs set the Animation or Costume bit of `unavailable` on the next frame. The pack cannot ask the host to download an outfit, equip items or change inventory. A swap changes only which actor plays the field; it loads that actor's assets through the game's own factory.

The host releases movement, returns a set speed to the game, restores visuals, closes the overlay and discards guest state on focus loss, blocked gameplay, actor or scene changes, and removal. A finished swap is such an actor change: the program starts again on the new character and reads the outcome from `Input.swapState`. A swap still working when the program is removed or fails is dropped: the character on screen stays, and an actor it made is switched off, also if it finishes loading later. A trap, invalid command or fuel exhaustion disables the program until the file changes or the player restarts.

## Test the native adapter

Build the host's Rust static library with Cargo. On Windows use the GNU target and MinGW. Pass its path to the same builder, for example on Linux with GCC.

```sh
cargo build --manifest-path host/field_vm/Cargo.toml --locked --release
python build/native_player/tests/run_game_hooks.py --vm host/field_vm/target/release/libreincomp_field.a
```

The test uses the real interpreter with simulated Unity objects and runs both desktop and handheld code paths. Before distributing an actor-specific pack, check physical controls, overlay placement, the exact clips and renderers, and restoration after menus or scene changes on each intended game edition.
