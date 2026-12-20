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
    "actor": "hero",
    "animations": [{"clip": "wave", "state": "idle"}],
    "costumes": [{"parts": [{"source": "body", "target": "coat", "mode": "variant"}]}]
  }
}
```

Put the manifest in `actions/mod.json`. Build the guest and check the archive against all four importers.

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

Export a bounded memory and `field(i32) -> i32`. The host calls `field(0)` for the input offset, `field(1)` for the unused motion bank and `field(2)` for the output offset. Use the fixed-width little-endian structures in the header. Each frame copies 144 bytes in and 864 bytes out. The ABI tag is `RGH1`. Modules have no imports or start function, a 512 KiB file limit, a 16 MiB memory limit and an interpreter fuel limit per frame.

- **Input** includes the scene, actor ID, position, direction, movement level and capacity, elapsed seconds, button edges, pointer position, current selections and capability bits. The first frame after attach sets `first`. A temporary diagnostic widget can display the actor ID from `Input.actor`. Filter any angle brackets before displaying text.
- **Movement** uses the actor's own Move and Stop calls. Set `drive` to `Drive::Move`, give a nonzero horizontal vector with each component between −1 and 1, and request level 1–3. The host normalizes direction and limits speed to the actor's capacity. `Drive::Stop` requests a stop. `Drive::Stock` releases control after stopping a previously scripted move.
- **Animation** selects one of at most 16 clips by one-based index, loaded by the game or shipped in the pack. Specify a state to replace its animation temporarily. Omit the state for a one-shot in a free slot. Return to zero to clear the selection or retrigger a clip. The example toggles the first slot on **LB + Y**.
- **Costume** selects one of at most eight outfits by one-based index. Zero restores the original. Each outfit has one to eight distinct source and target pairs. The example toggles the first outfit on **LB + X**. **B** resets both selections.
- **Buttons** expose `held`, `pressed` and `released` masks. `chord(LB | X)` fires once when the last required button goes down. The logical buttons are A, B, X, Y, LB, RB and four directions. On desktop the defaults are Enter or E, Escape, R, Space, Q, F and arrows or WASD. Touch contributes a Touch bit and up to two simultaneous widget hits.
- **Overlay** supports eight rectangles, centered in a 1280 × 720 area with positive Y upward. The area scales uniformly to fit the display. Keep rectangles inside that area, 24–880 units wide and 24–180 high. Colors use RGBA with alpha in the low byte. Labels allow 79 printable ASCII characters excluding angle brackets plus a terminating zero. A hit sets bit `FirstWidget << index` for the topmost previous-frame widget and optionally one logical button. All indexing here starts at zero.

## Visual compatibility and cleanup

Each costume source is the transform name of a skinned renderer on the current actor. A **variant** target names another renderer on the same model with an active GameObject. The host hides the source and shows the target. **materials** uses a unique, loaded donor mesh name and requires the same material slot count. **mesh** additionally requires matching bone names in order and the player's bone API. Check the MeshSwap capability before offering it. All parts are checked before changing the model.

Clip and donor names must resolve uniquely among loaded resources, except clips marked `pack`, which resolve in the pack's bundle and stay cached while it is loaded. Resolution is cached per actor attachment, including misses. Clear the selection and reattach after loading new assets. Missing assets or incompatible rigs set the Animation or Costume bit of `unavailable` on the next frame. The pack cannot ask the host to download an outfit, equip items or change inventory.

The host releases movement, restores visuals, closes the overlay and discards guest state on focus loss, blocked gameplay, actor or scene changes, and removal. A trap, invalid command or fuel exhaustion disables the program until the file changes or the player restarts.

## Test the native adapter

Build the host's Rust static library with Cargo. On Windows use the GNU target and MinGW. Pass its path to the same builder, for example on Linux with GCC.

```sh
cargo build --manifest-path host/field_vm/Cargo.toml --locked --release
python build/native_player/tests/run_game_hooks.py --vm host/field_vm/target/release/libreincomp_field.a
```

The test uses the real interpreter with simulated Unity objects and runs both desktop and handheld code paths. Before distributing an actor-specific pack, check physical controls, overlay placement, the exact clips and renderers, and restoration after menus or scene changes on each intended game edition.
