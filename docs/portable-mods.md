# One mod ZIP for desktop and mobile

Use one `api: 1` manifest and one ZIP for Windows, Linux, Android and iOS. Bunker manages installation, options and load order. The game plays the story. Each installation keeps its own settings and progress.

[Build your first mod](build-a-mod.md) covers drawing a picturebook or writing a dialogue scene, packaging it, playing it and publishing an update.

## New campaigns and mechanics

For a new level, use the [portable campaign guide](portable-campaigns.md). Choose [picturebooks](picturebooks.md) for 2D exploration, [fields](portable-fields.md) for programmable 3D encounters or [gameplay tools](external-gameplay.md) for settings and controls. Keep authored content in your own folder outside the checkout.

For a compatible update, choose **Import ZIP** again with the new version. Check the author, digest and version, choose **Update files**, then **Apply changes**. Restore one previous version from **Package details**. A pack's settings and campaign revision determine which saved options and checkpoint carry over. [Installation and recovery](external-mods.md#playing-with-mods) covers author folders and uninstalling.

## Play an external pack

1. Back up your save. Finish or retire from any active quest before updating a pack that supplies it.
2. Open **Bunker → Pod Programs → External Mods → Import ZIP**. Choose the individual pack. On a phone select the compressed ZIP in Files.
3. Set options under its entry, enable the pack and apply changes. Restart if prompted.
4. Return to the game. Use the location shown in the manager. Story entries can appear under **Quests → Subquests** or **Menu**. A new field can register a native quest with its own chapter and results.

On a phone, tap a choice to advance. On a walking route, tap to walk and tap an interaction prompt to use it. **Back** leaves the scene. To uninstall a pack on a phone, disable it, apply and select **Package details → Remove**. Saved options stay on the device.

## Build a pack

Use Python 3.11 or newer from the repository root or an unpacked creator kit.

```sh
python -m pip install "pydantic>=1.10.17,<3" msgpack
python build/mod_pack.py ../my-project -o ../my-project.zip
python build/mod_pack.py ../my-project.zip
```

Put `mod.json` and any referenced assets in your project folder. Share only the individual project ZIP. A pack without media needs only its manifest.

The builder collects referenced files, then imports the same ZIP into a temporary library for each target. It resolves default options and encodes the story index. If a check fails, the builder leaves any previous output ZIP intact. Different platform digests are normal when the selected images differ. The last line identifies the entire ZIP by SHA-256.

Play every branch with the intended game edition. The check does not run plugins, decode media, look up quest IDs in the game database or test the game on hardware. The [full guide](external-mods.md) covers options, character definitions, walking routes, data edits and desktop extensions.

## Media variants

By default all platforms use the filenames in the scenes and character definitions. For a smaller phone image, add this optional top-level field to the same manifest.

```json
{
  "variants": {
    "android": {"platform.png": "platform-small.png"},
    "ios": {"platform.png": "platform-small.png"}
  }
}
```

For example, use a 1920 × 1080 background and a 960 × 540 phone version. Both are in the ZIP. Each installation copies only its selected image. Every scene still references `platform.png`. A variant must name a referenced asset and preserve its kind. Images support PNG and JPEG, music accepts WAV, MP3 and OGG, and legacy walking routes use `.field` for decks and actors. Campaign levels can use [3D models and PNG textures](portable-campaigns.md#models-and-animation). Keep sprite layouts, field scale and animation frames compatible.

## What can travel together

| Content | Where it runs |
| --- | --- |
| [Saved campaigns, new 3D levels, in-game screens and real-time battle actions](portable-campaigns.md) | All four updated local players. A native encounter needs matching game data and installed assets. |
| Stories, choices, character portraits, music, walking scenes and per-mod options | All four supported player builds |
| [Gameplay settings, challenge rewards, item conversions and TRAIL camera profiles](external-gameplay.md) | Updated local Windows, Linux, Android and iOS players with the matching manager, server and native modules |
| Quest, event, character and other table edits | Players with matching game data, IDs and required assets |
| Native plugins | Compatible Windows or Linux builds named by the pack |
| [UnityFS bundle replacements](external-mods.md#replacing-unity-assets) | Each player the pack supplies bundles for: Windows and Linux take converted desktop bundles, Android and iOS take bundles built for that phone platform |
| [Custom 3D field with its own logic](portable-fields.md) | Local players with the shared `field-v1` interface and compatible game data |

By default each patch applies everywhere. Add `"platforms": ["android", "ios"]` to a patch to target only those players. Use the same identifiers for shared quests and progress. Keep platform differences limited to the records that need them.

For desktop-only packs use `--target windows` or `--target linux`. The importer checks each selected platform before applying changes. A portable field uses approved rendering materials and idle maps for that game edition. Its quest ID, program and artwork can change without a new player build.

## Multiplayer servers

Build the launcher and native player from this checkout with the matching prepared multiplayer Bunker source and server. The normal release pin still selects the older single-save server. A replacement launcher alone cannot enable account support. For local development, supply the prepared Bunker tree to the desktop build with --bunker.

Use **Modify server → Another computer** and enter the address and public key from the host. Use **Pod Programs** to pair, switch devices, approve optional downloads or change **This device** and **My player**. Device choices override the player choices, then host defaults. The host publishes compatible packs through scripts/shared_mods.py in Bunker. See docs/MULTIPLAYER.md in that checkout for the account and publication commands.

## Follow camera programs

A pack can include a nonempty camera profile and an optional cameraProgram path to a .wasm resource. This camera-v1 program runs only while the follow profile is active. It uses the field interpreter and the import-free field(i32) → i32 entry point. The program exports a bounded memory and that function only. The byte limit is 512 KiB, with 16 MiB of memory. The host calls field(0) for the input offset, field(1) for the unused motion bank and field(2) for the output offset each frame.

The [camera header](../build/native_player/external-program.h) specifies the little-endian input and output structs. CameraSample contains version 1, recenter, elapsed seconds, actor position and yaw, look deltas, both sticks and FOV. CameraCommand returns version 1, recenter (0 or 1), look deltas in degrees (±45), right stick components (±1) and FOV in degrees (25–95). A trap, out-of-bounds access or invalid command disables the program and leaves the built-in camera in control. The program cannot change an actor or load a native library.

## Scripted field controls

Use [game hooks](game-hooks.md) for movement, temporary animation and costume changes, button combinations and text or touch overlays in the main game. A pack can provide one `gameProgram` alongside its camera profile. The same ZIP works with local players and the Bunker shared pack publisher.

## Building the mobile players

On the updated Bunker branch, build Android or iOS normally. The manager and interpreter are included. For the older Bunker release pinned here, use the backport instructions below.

The preparation step also installs the [Everything open defaults](builder-content.md)
and [monthly Mama Medal exchanges](playing.md#spending-monthly-mama-medals)
for Android and iOS. Run the step before the builder patches the original
master data. These features work with no external mods enabled.

The older integration lives in [prepare_mobile_mods.py](../build/prepare_mobile_mods.py). Install a build containing the manager before importing ZIPs.

1. Use a dedicated Bunker source tree at the release in `bunker.lock.json`. Run Bunker's normal `scripts/prepare.py` step first.
2. From the re[in]comp repository run `python build/prepare_mobile_mods.py /path/to/prepared/bunker`. This modifies that source tree in place. The step is repeatable on an integrated tree. For a new upstream preparation, start with a fresh checkout since Bunker checks its generated files for local edits.
3. Install Rust 1.86+ and Cargo. Use `rustup target add aarch64-linux-android` for Android, `rustup target add aarch64-apple-ios` for iPhones or `rustup target add aarch64-apple-ios-sim` for Apple Silicon simulators. On Android run the normal `android/tools/build_native.sh` and Gradle build. On iOS perform the integration before `ios/tools/build_python.py` and `ios/tools/build_framework.sh`, then build and sign with the Apple toolchain. Keep the modified Python tree, templates and native renderer together.
4. Test on each device with local play. Import your book, change an option, launch from Subquests, follow each branch and exit. Check a drag through the list does not activate a story. Disable and apply, verify the entry disappears, then remove the pack and reimport it to verify the saved option.

The same build step installs the scene adapter, Python pack reader, server rules and native camera and gameplay modules. Rebuild the server, player and manager together. Replacing only the web UI leaves the game without its scene controller or gameplay hooks.

The mobile app stores imports in its private tools directory. Local Pod Programs writes the enabled story index and selected media there. The built-in Unity reader handles touch input in the game. Remote sessions disable local stories. The field interpreter runs import-free WebAssembly with fixed resource limits. Phone players do not load native mod libraries.
