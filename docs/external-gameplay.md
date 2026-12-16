# Gameplay packs and camera profiles

A local pack can configure **all 23 controls on the Mods page and the four Battle Mods controls**. The player implements the underlying switches. A pack can also describe independent numeric edits, incoming item conversions, challenge bonuses and a third-person camera. This gives authors two ways to build Weakness Only, for example. They can set the existing switch or write their own damage curve and bonus.

## Try a pack

Use a player built with these gameplay extensions and a matching local Bunker server. Older readers can reject the new fields even though the archive format is still API 1. Back up your save before testing.

1. Open **Bunker → Pod Programs → External Mods → Import ZIP**. Import one pack with `mod.json` at its root.
2. Select its entry, adjust **Options**, enable it and select **Apply changes**. Confirm the review. Changes to game data can return you to the title screen. Restart after changing player controls, particularly startup and battle options.
3. Close Bunker and play. Disable the pack and apply again to release its settings. Earned currency, spent items and quest progress remain in your save.

## Build your own pack

Keep the project folder and ZIP outside the checkout. See [Build your first mod](build-a-mod.md) for dependencies. Validate your own files with [the pack builder](../build/mod_pack.py).

```sh
python build/mod_pack.py ../my-project -o ../my-project.zip
python build/mod_pack.py ../my-project.zip
```

For a starting point for one of the built-in controls, run `python build/mod_examples.py ../my-controls`. The [generator](../build/mod_examples.py) produces one data-only ZIP per control on demand and checks each against the four importers. Extract the ZIP you want into a new project directory and give it a new ID, title, version and author.

Use `python build/mod_kit.py ../creator-tools` to produce the [offline authoring kit](../build/mod_kit.py). Its editor opens a blank workspace. Pack collections and installed mods stay separate from the kit.

## Test a release against game data

The [manager check](../build/native_player/tests/verify_gameplay.py) imports supplied ZIPs, applies each selection twice, disables it and checks that the master data and built-in preferences return to their original values. It uses a temporary profile, a local staged Bunker app and a copy of the supplied Global master. It does not start the game or approve native plugins.

```sh
python build/native_player/tests/verify_gameplay.py --target windows --app /path/to/pods/app --packages /path/to/pods/packages --master /path/to/original-master.bin.e --revisions /path/to/assets/revisions --pack ../my-project.zip
```

Run once per target. Use `--packs DIRECTORY` for a directory of individual data-only ZIPs, or repeat `--pack FILE` and add `--together` to check a load order and its dependencies. Test the result in the game as well.

## Settings and options

Omitted keys inherit the player's choices. An explicit `false` holds a switch off. Each setting has one owner at a time. Two enabled packs cannot control the same setting, even if their values agree. The two casting fields form one group. Each pack can combine these fields internally. The manager previews conflicts and checks again on Apply.

```json
{
  "options": {
    "free": {"type":"toggle","label":"Free skips","default":true},
    "rank": {"type":"select","label":"Enemy strength","default":"normal",
             "choices":{"normal":"Normal","hard":"Hard"}}
  },
  "effects": {
    "freeSkips": {"option":"free"},
    "hardEnemies": {"option":"rank","choices":{"normal":1,"hard":1.5}}
  }
}
```

Use a literal value, a compatible toggle or integer slider, or a select with a typed value for every choice. Use a mapped select for discrete difficulty levels. Every branch is validated before import.

| Area | Keys in `effects` | Values |
| --- | --- | --- |
| Quests | `staminaFree`, `unlimitedDailyPlays`, `freeSkips` | Boolean |
| Results | `rewardMultiplier`, `expMultiplier` | Integers 1–10 |
| Items and shops | `staminaItemsToGold`, `ticketsToGems`, `shopUnlimited`, `lostItemGems` | Boolean |
| Summons | `noDuplicateFourStar`, `pityRewards` | Boolean |
| World | `storyFriends`, `storyCharacter`, `storyCharacters` | Boolean for friends, one costume and a map for casting |
| Challenges | `hardEnemies`, `weaknessOnly`, `slowSkills` | Enemy strength 1, 1.5, 2, 3 or 5. The others are booleans |
| Combat and camera | `realTimeBattles`, `freeCamera` | Boolean |
| Startup and interface | `skipStartup`, `skipMamaNews`, `hideRewardCounts`, `hideRoulette` | Boolean |
| Battle Mods | `noDeath`, `oneHit`, `zeroCooldown`, `storyBattles` | Boolean. The last switch extends the first three beyond the Arena |

### Story casting

`storyCharacter` sets a default for the six main roles. `storyCharacters` maps the ID of an existing role to a replacement, with zero keeping the original. The 25 role IDs are listed in [effects.py](../build/native_player/external_mods/effects.py). Use positive costume IDs or one of the three supported negative companion IDs. Replacements must exist in the selected edition. These settings reuse the game's models and Bunker's motion generation.

```json
{
  "options": {"lead":{"type":"costume","label":"Replace {role}","default":0}},
  "effects": {"storyCharacters":{"10105":{"option":"lead"},"10113":0}}
}
```

The costume picker uses locally resolved names. Open the game's content first if a fresh install has yet to build its catalog. The per-character example gives every role a selector.

## Numeric table edits

`match` accepts exact values and inclusive `min` or `max` bounds on integer columns. `scale` changes each matched integer or long using its own existing value. A patch may set and scale different columns.

```json
{
  "table": "m_battle_attribute_damage_coefficient_group",
  "match": {"AttributeDamageCoefficientGroupId":1, "DamageCoefficientPermil":{"max":1000}},
  "scale": {"DamageCoefficientPermil":{"by":1,"divide":2,"rounding":"down"}}
}
```

`by` is a nonnegative 32-bit integer or a nonnegative slider reference. `divide` defaults to 1 and must be positive. Rounding supports `down` (default), `up` or `nearest` with ties toward positive infinity. A missing column, zero matches or overflow cancels the rebuild. Patches run in load order after Bunker's transforms. Overlapping table edits can still compound. Use `conflicts` for known incompatible packs.

## Server rules

```json
{
  "rules": [
    {"event":"challenge","multiplier":2},
    {"event":"grant","item":1002,"to":"gems","amount":300,"when":"exchange"}
  ],
  "options": {"exchange":{"type":"toggle","label":"Exchange incoming tickets","default":false}}
}
```

- A challenge rule requests a reward multiplier of 1–10. The combined challenge multiplier caps at ×10. The normal new-day pause, Comfort exclusions and protected rewards still apply. A rule can grant a bonus without a built-in challenge switch.
- A grant rule converts each incoming unit of a consumable ID to free `gems` or `gold`. The positive amount can come from an option. One active rule can own each item ID. The custom rule runs before the normal exchange rules. Existing inventory is untouched. Conversions count as Comfort. Invalid quantities and signed 32-bit overflow skip the custom exchange.
- Both rules accept an optional `when` toggle. Turn it off to omit the rule.

## Camera profile

Any pack with a nonempty `camera` object owns `freeCamera`. Do not also specify that switch. For example, `"camera":{"distance":375,"shoulder":30,"collision":true}` uses defaults for the remaining parameters.

| Field | Default | Range |
| --- | --- | --- |
| `distance` | 400 cm | 100–1500 |
| `height` | 140 cm | 30–400 |
| `shoulder` | 0 cm | −150–150 |
| `pitch` | 12° | −20–65 |
| `fov` | 50° | 25–95 |
| `tracking` | 65 | 0–100 |
| `turnPull` | 20% | 0–60 |
| `collision` | true | Boolean |

To enable the inertial follow camera, set `"inertia":true` in `camera`. Its default distance, height and pitch are 380 cm, 170 cm and 4°. The other shared defaults still apply. A sprint threshold must be at least as high as the running threshold.

| Additional field | Default | Range |
| --- | --- | --- |
| `runDistance` | 480 cm | 100–1500 |
| `sprintDistance` | 500 cm | 100–1500 |
| `runSpeed` | 200 cm/s | 25–1500 |
| `sprintSpeed` | 600 cm/s | 25–3000 |
| `sensitivity` | 100% | 25–200 |

Use the right stick, right mouse drag or a right-half touch drag to orbit. Home or R3 recenters. Tapping TRAIL again detaches, then CAM returns to the game camera. The keyboard equivalent is F6 to detach and F6 again to exit. Wall avoidance needs working collision queries and colliders in the scene. The player falls back to following without obstruction checks if the engine lacks a usable query.

## How changes reach the game

Pod Programs validates the selection and publishes derived `external-gameplay.json` and `external-player.conf` files beside the local save. The server reads gameplay overrides on its normal settings check. Startup and battle controls are read during initialization. The manager rebuilds affected master data from kept clean copies. If publishing fails, it restores the previous index and derived files. Apply again to repair missing derived settings.

The original `mods.json` and device settings remain the player's preferences. The built-in Mods page shows which controls a pack owns. Changes there are saved for later. A switch owned by a pack can be changed temporarily in the in-game Battle Mods menu. Unclaimed switches still save normally.

## Standalone hosts

A standalone Bunker operator can use [mod_server.py](../build/mod_server.py) to compile a selection without opening a player. Use it on a standalone data directory you manage. The local player manager owns the file in a regular local installation.

The compiler accepts data-only ZIPs containing just `mod.json` at the root. It supports both server rule types plus `staminaFree`, `unlimitedDailyPlays`, `freeSkips`, `rewardMultiplier`, `expMultiplier`, `staminaItemsToGold`, `ticketsToGems`, `shopUnlimited`, `lostItemGems`, `noDuplicateFourStar`, `pityRewards` and `storyFriends`. A pack that also changes the master, supplies media or uses a player feature is rejected as a whole.

Save these option overrides as `options.json`.

```json
{"example-free-skips":{"value":true},"example-exp-multiplier":{"value":3}}
```

From the extracted creator kit, generate the controls and preview the host settings with your own options file.

```sh
python build/mod_examples.py ../my-controls
python build/mod_server.py ../my-controls/free-skips.zip ../my-controls/exp-multiplier.zip --options ../options.json
```

To publish, append `--output /path/to/standalone/data`. The compiler creates missing directories. Double-check the server data path. Back up an existing `external-gameplay.json` and supply `--replace` to replace it deliberately. To return to ordinary host preferences, move the generated file out of that folder while the server is stopped. Keep the matching server binary. The compiler never starts a listener or accepts remote credentials.

## Which pull request features are portable?

- [Bunker #28](https://github.com/veritr1x/bunker/pull/28) supplies the motion model for inertial camera profiles. The [credited MIT source](../build/native_player/external-inertia.h) is compiled into the player. A pack can expose the camera settings under its entry. [The comparison test](../build/native_player/tests/inertia-camera.c) drives the adapter and the reference integrator with the same simulated paths. The tests compare position, angles, steering, obstruction and recovery across 30, 60, 144 and 240 Hz. This bounds the comparison to synthetic inputs. Actual fields can have different colliders and timing.
- [re[in]comp #26](https://github.com/veritr1x/reincomp/pull/26) and [Bunker #27](https://github.com/veritr1x/bunker/pull/27) cover remote play and standalone hosting. Operators can now load compatible gameplay ZIPs on the host. Connecting, choosing a network address and starting a server still belong to the launcher. It runs before a local game pack can be selected. Remote sessions do not import local clients' executable plugins.

### Language and font changes

[Bunker #29](https://github.com/veritr1x/bunker/pull/29) changes translations. These already have a separate import path. Build a language JSON with Bunker's `scripts/language_packs.py` in the matching translation checkout and choose **Pod Programs → Language → Load a pack**. Keep the Global client set to English for those replacements. A language file has its own schema and must go through the language reader. Text for original external scenes, buttons and journal entries belongs in the mod's manifest.

[Bunker #30](https://github.com/veritr1x/bunker/pull/30) changes the build tools for the player's fonts. [Bunker #31](https://github.com/veritr1x/bunker/pull/31) changes server rendering of summon and prize details. Neither operation is a gameplay data override. Translation authors can supply words to the existing reader. Changes to how the player draws or looks up those words require matching player or server code.

## What authors can change

| Goal | Shared pack feature | Scope |
| --- | --- | --- |
| Remember a choice, a companion or a completed fight | [Campaign variables and events](portable-campaigns.md#actions-and-events) | Local profile and campaign revision, with checkpoint backups |
| Build an original 3D location and cast | [Models and animation](portable-campaigns.md#models-and-animation), actors, navigation, triggers and camera cues | Orthographic scenes with rigid animated parts, PNG textures and OBJ import |
| Create a native battle and rewards | [Encounters](portable-campaigns.md#native-encounters) | New quest, wave and enemy records using installed battle assets |
| Change combat behavior | [Tactics and techniques](portable-campaigns.md#battle-actions) | Real-time behavior, action sequences, priorities, target selection, cooldowns and input timing |
| Design a new screen or in-game control | [Menu entries, buttons and widgets](portable-campaigns.md#screens-and-controls) | Authored scenes, available game menu slots and four battle slots |
| Write additional logic | [Integer expressions and guarded actions](portable-campaigns.md#actions-and-events) | Portable logic with no filesystem, networking or executable access |

The player supplies the supported operations. A portable pack cannot modify arbitrary Unity methods, replace the renderer or networking stack, install a new native runtime or add arbitrary widgets to every built-in screen. Trusted desktop plugins can provide custom native behavior through the [desktop API](external-mods.md). A [portable field](portable-fields.md) can supply custom movement, staging, camera logic and interactions through a bounded WebAssembly program. That program uses the same input and rendering interface on phones and desktop. Native plugins remain desktop-only.
