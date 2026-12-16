# Build a playable 3D Record

A portable field lets a mod supply the code for an interactive scene. Use it for authored movement, a custom camera, dialogue timing, a companion, animations and interactions. For a branching story with standard controls, the [campaign format](portable-campaigns.md) is a simpler starting point.

A local Global 3.7.1 player needs the `field-v1` interpreter and matching Bunker integration. Once that is installed, authors can change the program and assets by replacing one mod ZIP. The same archive targets Windows x64, Linux x86-64, Android ARM64 and iOS ARM64.

## Start a project outside the checkout

1. Set up Python 3.11 or later with `python -m pip install "pydantic>=1.10.17,<3" msgpack` and a WASI SDK C++17 compiler.
2. Create a folder for your manifest, controller and assets beside the checkout. Use the shared [field SDK](../sdk/field) from the checkout or extracted creator kit. The builder can also use a copy of the SDK in your own project.
3. Compile your controller with `compile_field`, assemble your archive and maps, and call `package` from [build_field.py](../sdk/field/build_field.py). Validate the resulting ZIP with `python build/mod_pack.py ../my-field.zip`.
4. Import the ZIP through **Pod Programs → External Mods** on a separate test profile. Apply and restart. Check the new entry, every interaction, battle results and replay from Subquests.

## Link the quest to the game

In `mod.json`, set `api` to 1 and include a unique ID, name, author and version. Keep your chapter and quest labels short enough for the in-game layout. Put field settings under `options` so they appear directly under the mod's entry.

| Manifest field | Purpose |
| --- | --- |
| `stage.runtime` | Set this to `field-v1`. |
| `stage.file`, `stage.program` | Relative paths to your typed `.stage` archive and compiled `.wasm` program. |
| `stage.maps.android`, `stage.maps.ios` | The two unmodified idle event maps for this edition. |
| `stage.chapter`, `stage.quest` | Positive IDs for new rows linked through the chapter, sequence group and sequence. |
| `name`, `stage.subtitle`, `stage.banner` | The chapter title, quest title and image key for the chapter card. |
| `stage.settings` | Up to 32 option IDs in program order. Toggles become 0 or 1, sliders keep their integer values and selects become zero-based choice indices. |
| `stage.scenes` | One to 64 distinct scene IDs in quest order, each with an environment key. Mark type 3 encounters with `battle: true`. Use type 4 for interactive fields. |

Insert your own schedule, scenes, encounter, wave and any rental decks using [table patches](external-mods.md). The manager checks ownership through the event sequence and requires the corresponding battle row. An optional battle actor maps an `ally` or `enemy` model to a stage portrait, once per side. Keep the IDs unique across packs. Use `platforms` only for rows that differ, such as the phone event map.

## Write the field controller

Include [program.h](../sdk/field/program.h) from one translation unit and finish it with `REINCOMP_FIELD(update)`, where `update` is your no-argument frame function. [frame.h](../sdk/field/frame.h) defines the binary interface. The builder compiles one WebAssembly v1 module for every platform. There is no JIT, filesystem, networking, native engine access, system clock or WASI import available to the program.

- Each scene gets a new instance. On `input.first`, build the output layout. Load a world with `Scenery::load`, create actors with `actor` and compose a HUD with `box` and `label`. Use a parent of −1 for the canvas. Each parent must come before its children. Keep the world, actor identities and widget layout fixed for the scene. Hide and show elements as needed.
- On later frames update the current layout in place. Set `output.camera` with an eye, target and field of view. Set named part transforms and joint poses. Use `tracks` to read a named rig's motion bank. Interpolate walking poses using distance travelled.
- Read `input.controls.dt` in seconds. Pointer coordinates have their origin at the lower left. Track press, drag and release separately. Clear gestures when input becomes inactive. Use `input.touch` for touch-specific hints. Keep pointer, controller and keyboard input equivalent.
- Use `play("bell", gain, pan)` for a cue stored as `audio/bell`. Set the optional loop on the first frame and vary its gain from 0 to 1. The helper resets the one-shot cue list and checkpoint action each frame.
- A field can set `output.transition` to `Output::Advance` or `Output::Retire`. To resume safely, version the bytes in `output.save`, set `saveLength` and request `Output::Write`. Read `input.save` only after validating its length, version and scene. Request `Output::Clear` when the attempt ends. The game chooses the scene on resume and owns completion and rewards.
- In a battle, use `input.actors` and the live pose data to stage visuals. The program must leave transitions, pause, saves and the camera to the battle controller. Use [gameplay packs](external-gameplay.md) for supported changes to combat rules.

## Package the resources

[build_field.py](../sdk/field/build_field.py) provides `compile_field`, `system_files`, `archive`, `unpack` and `package`. The `RFS1` archive maps each ASCII resource name to a type and payload. Names are 1–63 bytes. Image payloads are PNGs. Sound payloads are mono signed 16-bit little-endian PCM at 24 kHz. Use `PANNED` for directional effects. The [archive reader](../host/fields/archive.h) shows the world, rig, joint, texture and motion formats.

The player verifies only the shared Unity material and idle event map against the edition's [template fingerprints](../build/native_player/external_mods/field-assets.json). The level geometry, characters, program, music, images and story have their own content hashes calculated during import. Bunker writes an `RFI1` index with the chosen options, assets and scene bindings on Apply. Keep that generated index out of the ZIP.

| Limit | Maximum |
| --- | --- |
| Program | 512 KiB, one bounded memory up to 16 MiB, no imports or start function, only `field` and `memory` exported |
| Interpreter | 1,000,000 fuel units at initialization and 4,000,000 per frame |
| Shared archive | 128 MiB and 4,096 named resources |
| Rig data | 12 rigs, 256 joints per rig and 12 MiB of motion data in total |
| Per frame | 96 movable parts, 8 actors, 48 widgets and 12 one-shot sounds |
| Checkpoint | 4,096 bytes per profile and mod |
| Installation | 32 active field packs |

Run `python build/mod_pack.py path/to/pack.zip` after packaging. It uses all four importers in temporary folders. Import checks the format and bindings without executing the program. The interpreter validates the instructions before play and the player checks the frame output before rendering. Test a clean install, option changes, suspend, resume, first clear, **Try Again**, retirement and removal on a separate save. A successful import alone does not establish device compatibility.
