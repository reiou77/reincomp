# External Mods

Open **Bunker → Pod Programs → External Mods** in a local build with mod support. On desktop, press **Ctrl+B** to open Bunker. The cube icon in the **Mods** toolbar opens the same manager. ZIP installation is local. The optional [multiplayer mode](portable-mods.md#multiplayer-servers) shows host-published packs and personal settings in Pod Programs.

Windows, Linux, Android and iOS share [one ZIP format](portable-mods.md). Mobile builds need the [mobile integration](portable-mods.md#building-the-mobile-players). The same pack can add in-game stories, images, music, options and table edits. Native plugins require a compatible desktop player. Unity bundle replacements are declared per player, as described in [Replacing Unity assets](#replacing-unity-assets). [Portable 3D quests](portable-fields.md) include their own field program and assets in the ZIP.

See [Gameplay packs and camera profiles](external-gameplay.md) for 27 configurable settings, item conversions, challenge rewards, numeric table edits and a third-person camera. These require a player built with the gameplay extensions.

See [Portable campaigns](portable-campaigns.md) to make new 3D areas, import models, add a character, remember choices, create battles and rewards, or draw your own screens and touch controls. A data-only campaign works without registering a new native stage.

## Playing with mods

1. **Back up your save** in Pod Programs → Save data. Mods can change which IDs your save refers to. Removing a mod does not undo earned rewards, progress or other saved changes.
2. Choose **Import ZIP** and select your mod archive. On phones, pick the ZIP from Files and leave it compressed. New packs start disabled. On desktop, you can also put a loose pack under the path shown in Installation help and select **Refresh**.
3. Select a mod to see its **Options**. Enable the packs you want. Load requirements first using **Earlier** and **Later**. A diamond marks mods with pending edits. Select **Apply changes** to review the load order and compare old and new values before confirming. The manager remembers options even for disabled packs. **Reset defaults** affects the selected pack. **Discard** cancels pending edits.
4. Game data changes can return you to the title screen. Restart the game to load or unload native plugins and replacement bundles, or to change plugin settings. Restart after enabling, disabling or updating a portable field on any platform.
5. Close Bunker and enter the Cage. Open Mama’s menu and choose **Quests → Subquests**. Packs that add a normal quest appear in the category specified by their author.

The manager displays the route to each active story. A pack can choose **Quests → Subquests**, **Mama’s Menu** or both. Look under **More** when several packs share the menu. Select **Begin**, **Continue** or **Replay** where applicable. A direct menu entry can open the scene immediately. Press **Esc** or select **Back** to step out.

In the new design, press **/** to search by mod or author. Use **↑** and **↓** on a mod name to switch entries. **Esc** clears a focused search or closes the open dialog first.

**Only approve native plugins from authors you trust.** DLLs and shared libraries run with the permissions of your user account and can access your files. The manager requires explicit confirmation and the launcher checks the applied binary's SHA-256 before each launch. A checksum identifies bytes and says nothing about their safety.

To update, choose **Import ZIP** with the same pack ID and review the author, version and digest. **Update files** replaces the library copy and retains one previous version. The game keeps its applied copy until **Apply changes**. The manager carries over compatible saved options and keeps the load position. A changed campaign revision uses a separate checkpoint. A desktop folder containing other files or using a different folder name must be updated manually.

To switch back, choose **Package details → Restore** and apply. This restores pack files. It cannot reverse changes already saved in the game. If an update fails against the installed data, restore the working files before trying a different version. A modified desktop plugin requires fresh approval.

Use **Disable all → Apply changes** to turn everything off. To remove a pack on a phone, disable it, apply, then choose **Package details → Remove**. This removes its installed and previous files while keeping saved options and game progress. On desktop, disable the pack, apply and move its source folder and any matching hidden `.previous-<id>-<digest>` backup out of the library. A missing folder leaves its applied copy active until the next Apply without that pack.

If a plugin prevents startup, set `REINCOMP_NO_NATIVE_MODS=1` in the launch environment. This skips native plugins and bundle replacements for that launch. On Windows, use the launcher's `-launcher` option to access Pod Programs before starting the game. Disable the affected mod and apply. A clean master snapshot and a matching save backup may be needed if a data patch or plugin has changed progression.

## Your first pack

[Build your first mod](build-a-mod.md) covers the visual editor and writing `mod.json` by hand. Create your project in a separate folder outside the game repository. On desktop you can work with a copy in the mods directory below.

To share a project, place its manifest and referenced files at the top level of one ZIP. Each archive contains one manifest. Import copies only files used on the current platform. Keep filenames beside the manifest, using letters, numbers, hyphens, underscores and dots. Manifest size is limited to 1 MiB, referenced files to 256 MiB per pack and archives to 1,024 entries. Linked files and folders are unsupported.

| Installation | Mods directory |
| --- | --- |
| Windows portable | `.bunker-player/data/mods` or `.bunker-player-jp/data/mods` |
| Windows unpacked | `data/mods` |
| Linux | `.reincomp/mods` or `.reincomp-jp/mods` |
| Android and iOS | App storage managed by **Import ZIP** and **Remove** |

Use a unique ID starting with a lowercase letter, followed by lowercase letters, digits, underscores or hyphens, up to 48 characters total. Keep the ID and option keys stable across releases. Use the same naming rules for character, scene and choice keys. Optional `requires` and `conflicts` arrays contain mod IDs. Dependencies must be enabled earlier. Later table edits see earlier edits. The last replacement of a bundle wins.

## Per-mod options

Each key under `options` defines a field with a `label`, a typed `default` and optional `help`.

| Type | Example definition |
| --- | --- |
| Switch | `{"type":"toggle","label":"Extra chapter","default":true}` |
| Integer slider | `{"type":"slider","label":"Power","min":500,"max":2000,"step":100,"default":1000}` |
| Dropdown | `{"type":"select","label":"Route","choices":{"east":"East","west":"West"},"default":"east"}` |
| Single-line text | `{"type":"text","label":"Pilot","default":"Sol"}` |
| Story costume from the local game | `{"type":"costume","label":"Stand-in","default":0}` |

Use `"when":"extra"` on a menu entry or patch to require a toggle named `extra`. Use `{pilot}` in scene text to insert the value of `pilot`. Dropdowns supply the key. Text is limited to 200 characters. Use `{"option":"power"}` as a patch value for a typed setting. Native code reads settings through `host->option` during initialization.

## Stories, characters and music

A `menu` item adds a story to both **Subquests** and **Menu** by default. Set `slot` to `subquests` or `menu` to place it in one location. Its `scene` identifies the opening scene. Each scene has plain `text` and can include a `speaker`, a background illustration in `image`, looping `music` and `choices` mapping scene IDs to captions. A character can have a `portrait`. A scene without choices ends the story on confirmation. Images support PNG and JPEG. Use WAV, OGG or MP3 audio supported by the target player. For smaller mobile assets, see [media variants](portable-mods.md#media-variants).

Bunker validates the pack and writes the enabled stories to a local index. Unity reads the index when you open either screen and draws the chapter in the game. The game keeps the original campaign and its save separate. To grant a roster character, register a quest or change rewards, use the linked game tables and assets below.

### Walkable scenes

[Walkable picturebooks](picturebooks.md) support hand-painted layers, sloping paths, automatic encounters and branching endings using the game's story text. Use [Picturebook](../build/picturebook/index.html) to create a new book or edit your own ZIP.

Add a `walk` object instead of choices to let the player move between interactions. Each `stops` entry supplies an `x` position, a `label` and a target `scene`. Direct a choice back to the walkable scene to resume at the same position. The optional `guide` names a toggle option for the on-screen directions.

- For a 3D field, supply a static `deck` and animated `actor` as local `.field` files. Distances use centimetres. Each field starts with an `R3D2` header. [The field reader](../host/mod_geometry.h) defines the mesh and texture layout.
- For an illustrated field, supply an image for `deck` and a horizontal sprite sheet for `actor`. Coordinates use a virtual height of 720. Set `floor` to the foot position from the top, `height` to the sprite height and `frames` to the number of cells. The first cell is idle. Add an optional foreground layer with `near`.
- `width` is the route length. `spawn` specifies the starting position. Keep every stop and the spawn point at least 40 units from the route boundaries. Give each door its own position.


## Game data and events

Find tables and exact column names in the packaged `pods/app/tools/schemas.json`. Check local rows in the player's writable `pods/masterdata` directory. Use `patches` to modify the game data Bunker serves. The layer runs after built-in challenges, story characters and language changes, including during normal Content and calendar rebuilds.

- **Update** all rows that match every field in `match` using `set` or [integer scaling](external-gameplay.md#numeric-table-edits). An empty match or a match that finds no records is rejected.
- **Clone** one matching row with `"clone":true` and supply a fresh key in `set`.
- **Insert** a complete row with `{"table":"m_…","insert":{…}}`. Provide every column. Inserts and clones require an unused first-column value except for the grouped tables below.
- Use JSON integers for integer and enum columns, booleans for bool, and strings for string. Values must fit the schema. Check the edition's IDs before sharing a data pack.

This example changes the neutral damage coefficient for ordinary player hits when `rebalance` is on. The slider supplies the coefficient in thousandths.

```json
{
  "table": "m_battle_attribute_damage_coefficient_group",
  "match": {"AttributeDamageCoefficientGroupId": 1, "AttributeCompatibilityType": 1},
  "set": {"DamageCoefficientPermil": {"option": "power"}},
  "when": "rebalance"
}
```

For example, the following entries create additional chapter and character **records** in the Global data. They reuse the original references and dates. Choose unused IDs for your pack.

```json
[
  {"table":"m_event_quest_chapter","match":{"EventQuestChapterId":1},"clone":true,
   "set":{"EventQuestChapterId":900001,"SortOrder":73}},
  {"table":"m_character","match":{"CharacterId":1001},"clone":true,
   "set":{"CharacterId":900002,"SortOrder":74}}
]
```

An independent event also needs dates, sequence groups, quests, scenes, text and any relevant banners and rewards. A playable character needs valid costumes, progression, actor resources and a way to acquire them. The manager checks field names and types. It cannot validate every cross-table reference, game rule or server assumption. Test with a disposable save. Server features with hardcoded behavior may require changes to Bunker itself.

### Adding a Character Quest

Start with a quest that has the interaction you want. Trace its sequence, schedule, battle, music and story map. Keep the installed resources that you want to reuse. Give your quest and its scenes unused IDs so the game can record a separate clear.

The manager keeps quest, scene, battle and music indexes sorted for the client's lookups. Grouped tables allow repeated parent IDs. Each complete key must be unique. The following are common keys. See [the index definitions](../build/native_player/external_mods/tables.py) for every column, including the three-part deck and skill keys.

| Table | Parent | Second column |
| --- | --- | --- |
| `m_event_quest_sequence_group` | `EventQuestSequenceGroupId` | `DifficultyType` |
| `m_event_quest_sequence` | `EventQuestSequenceId` | `SortOrder` |
| `m_quest_schedule_correspondence` | `QuestId` | `QuestScheduleId` |
| `m_battle_quest_scene_bgm` | `QuestSceneId` | `StartWaveNumber` |
| `m_battle_group` | `BattleGroupId` | `WaveNumber` |

A quest can occur only once within a sequence. When two packs request the same slot, choose another unused position in one manifest. A new title needs a distinct text ID. A shared story map also needs a way to select the new script. For a desktop plugin, check the current quest and each text key before passing a line to the game's parser. The game still runs the battle, walks the actor through the map, advances the text and handles results.

Test the original and the new entry from selection to results. Check that the boss preview appears, Cancel returns to the list, Start enters the right encounter, and the new quest records its own clear. Replay with **Battle Only** off. Finish or retire before disabling a quest mod, then restart and check the original list again.

### A new Record with playable 3D scenes

A [portable field](portable-fields.md) can give a chapter an outbound field, a native battle and a return field. Its manifest owns the chapter, sequence, schedule, quest, scenes, waves and any rental decks. The field program directs movement, interactions, animation, dialogue and camera.

1. Choose unused IDs. Insert the event chapter, sequence group, sequence, quest and scenes. Reserve a slot and supply the chapter illustration, title and quest subtitle. Confirm the new chapter points to your own quest.
2. Declare `stage.runtime` as `field-v1`. Name the program, shared artwork, phone maps, ordered settings and each scene. Use type 4 for fields and type 3 for battles. The game owns the battle and records results.
3. Write the scene controller using [the portable field interface](portable-fields.md). Read input and options, set the camera, place actors, play cues and draw prompts. Call the next-scene operation when the player finishes a field. Keep a small checkpoint for position and interactions within a scene.
4. Build the ZIP with [the field SDK](../sdk/field/build_field.py). Run `python build/mod_pack.py path/to/your.zip`. Try both endpoints, restart during each field, verify that retiring works and confirm that replaying does not grant a second first-clear reward.

Run `python build/native_player/tests/test_fields.py` to check chapter ownership and the mapping of native battle scenes. For the optional comparison against your own archive, see [development checks](#development-checks).

## Replacing Unity assets

Supply desktop UnityFS bundles built for the target player and its Unity version. Declare `bundles.windows` and/or `bundles.linux`. Each maps the original source bundle's 64-character lowercase SHA-256 to a local file ending in `.bundle`.

```json
{
  "bundles": {
    "windows": {"0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef":"stage-win.bundle"},
    "linux": {"0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef":"stage-linux.bundle"}
  }
}
```

Replace the example digest. Use the first 64 characters of the converted bundle cache filename, before the CRC. Windows uses `data/desktop-bundles-v2` and its verified stream indexes. Linux uses `$XDG_CACHE_HOME/reincomp/linux-bundles-v1` or `~/.cache/reincomp/linux-bundles-v1`. Preserve asset names, types and references expected by the caller. Replacements can supply art, models, audio and UI prefabs loaded through the desktop bundle path. Loose audio files belong to the story player. The cache and imported files stay intact.

Android and iOS players, including the Mac running the iOS app, take `bundles.android` and `bundles.ios`. Each maps the game's own asset path, as its `list.bin` names it with `)` between parts (for example `ui)costume)ch008001)ch008001_full`), to a local `.bundle` file. Supply an unmasked UnityFS bundle built for that phone platform, with uncompressed or LZ4 blocks. The importer refuses a bundle built for the other platform. When you apply, the phone looks up the path in its own game files, masks the bundle as the game's files are, and lets the local server list it with its size, md5 and CRC. The game downloads it the next time it starts or returns to its title screen. Disabling the pack brings the original back the same way.

```json
{
  "bundles": {
    "android": {"ui)costume)ch008001)ch008001_full": "costume-android.bundle"},
    "ios": {"ui)costume)ch008001)ch008001_full": "costume-ios.bundle"}
  }
}
```

A pack with any `bundles` entry needs one for each player that imports it, so list all four platforms for a pack that runs everywhere. The last enabled pack that replaces a path wins. Bundle replacements are not shared to other devices in multiplayer.

## Native plugins

The [C header](../sdk/reincomp_mod.h) defines API 1. Include `reincomp_mod.h` from your plugin. From the repository or extracted kit, build for your target platform using your own source path.

```sh
# Windows x86-64 with MinGW
gcc -std=c11 -shared -O2 -Isdk ../my-plugin/plugin.c -o ../my-plugin/plugin.dll
# Linux x86-64
gcc -std=c11 -shared -fPIC -O2 -Isdk ../my-plugin/plugin.c -o ../my-plugin/plugin.so
```

Declare the library filename under `native.windows` or `native.linux` in your manifest. Zip it with the compiled libraries for each target. Review the source before approving a plugin. Apply changes, restart the player and check `game.log` for initialization and skipped hooks.

- Export `reincomp_init`, check `host->api`, and fill the descriptor. Return zero to decline. Copy the function pointers you need. The host descriptor, ID and option strings are borrowed during initialization. Use self-contained libraries. Windows searches system directories for dependencies.
- `battle` runs on active real-time input updates in load order. It can change attack, held, dodge, party change and target cycle. Canceled inputs bypass filters. A warning below zero means no incoming attack.
- For other mechanics supply a static array of `ReincompHook` descriptors. Hooks target translated ARM64 guest entries for the running edition. Use `host->region`, the matching `game/heads-il2cpp.txt` or `game/jp/heads-il2cpp.txt`, and the edition's method metadata. Built-in entries have priority. The first plugin to claim a free entry wins.
- An entry callback may edit X0–X7 and V0–V7. Return zero to run the original function, or nonzero to supply the return registers yourself. Use the host's memory functions and `call` only with valid guest addresses on the calling guest thread. A nested call accepts up to six integer arguments. Calling the intercepted function recursively can overflow the stack. Never keep borrowed register snapshots or unrooted managed objects across callbacks.
- Native plugins remain loaded for the process lifetime. Invalid pointers, incompatible binaries or uncaught exceptions can crash the game. Keep callbacks short and thread-safe.

## Development checks

Run `python build/native_player/tests/test_shared_packs.py` to check one archive against all four player configurations, including mobile removal and desktop-only dependencies. See [the portable guide](portable-mods.md) for the pack builder.

Run `python build/native_player/tests/test_external_mods.py` with FastAPI, Jinja2, httpx, python-multipart and msgpack installed. `python recompiler/tests/runtime.py` tests the native interface, guest callbacks, mobile rendering and bundle paths using temporary fixtures. Run `go test ./...` in `launcher`. A new desktop player build is required to ship the host, launcher and packaged pages together. For local Windows builds add `--development` to the `build/portable.py` command in [BUILDING.md](../BUILDING.md) to allow a different package digest.

To compare a local field against a clean Windows installation, put the player's `pods/app` and `pods/packages` on `PYTHONPATH`. Set `REINCOMP_TEST_MASTER` to the clean Global master and `REINCOMP_TEST_RECORD` to an external field ZIP that inserts its own records. Run `python build/native_player/tests/test_fields.py`. It compares the resulting indexes in memory on all four targets. This optional check supports insertions and phone-specific changes to the new quest scenes.
