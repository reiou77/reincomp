# Portable campaigns

Build one ZIP with a story, original levels, custom screens or real-time combat rules. The matching local Windows, Linux, Android and iOS players read the same manifest. Players manage files and options in Bunker. All play happens in the game.

| Start here | What to edit | Where to play |
| --- | --- | --- |
| 3D area | [Models and animation](#models-and-animation) | Quests → Subquests |
| Puzzle | [Entry points and state](#entry-points-and-state) | Mama’s Menu |
| Battle controls | [Battle actions](#battle-actions) | Supported real-time quests |
| Camera | [Camera profiles](external-gameplay.md) | Ordinary fields |

Keep your project in its own directory beside the checkout. Run the following from the repository or extracted creator kit with Python 3.11 or later.

```sh
python -m pip install "pydantic>=1.10.17,<3" msgpack
python build/mod_pack.py ../my-campaign -o ../my-campaign.zip
python build/mod_pack.py ../my-campaign.zip
```

The builder checks the same ZIP against all four importers. A successful check validates structure, resources and compilation. Apply checks the installed game tables. Playtesting still matters for level navigation, UI legibility, camera framing and encounter balance.

## Make a screen interactive

Add the following fields to [your manifest](build-a-mod.md) to count button presses and switch scenes after the third press. Test leaving and returning after two taps. After completion, open the same entry again to check that the counter resets.

```json
{
  "menu": [{"slot":"menu", "direct":true, "title":"Your title", "scene":"radio"}],
  "campaign": {
    "revision": 1,
    "variables": {"sent":0},
    "actions": {
      "send": {"guard":"sent < 3", "add":{"sent":1}},
      "reply": {"when":{"sent":3}, "goto":"answer"}
    }
  },
  "scenes": {
    "radio": {
      "text": "",
      "layout": "custom",
      "widgets": [
        {"type":"panel", "rect":[0,0,1280,720], "color":"#223238"},
        {"type":"label", "rect":[200,205,880,70], "text":"Signals sent   {sent} / 3", "size":38},
        {"type":"meter", "rect":[380,302,520,10], "value":"sent", "max":3, "color":"#C38A4A"},
        {"type":"button", "rect":[480,380,320,84], "text":"Send", "action":"send", "bind":1}
      ],
      "timers": [{"afterMs":500, "repeat":true, "action":"reply"}]
    },
    "answer": {"text":"Three taps answer from the other side."}
  }
}
```

## Entry points and state

A `menu` entry names its opening `scene`. Choose `slot` as `menu`, `subquests` or `both` (default). A `when` toggle can hide an entry. Set `direct` to true to bypass the introductory selection when the entry is opened directly. Extra menu entries remain reachable under More. A campaign that launches a native battle must use `subquests` for every entry. Its generated chapter gets its own card. Use `campaign.cover` for a cover image or let the player render the level preview.

Use short stable names for scenes, variables, actions, models and the pack itself. Start each ID with a lowercase ASCII letter. Use up to 48 lowercase letters, digits, hyphens and underscores. Keep identifiers stable across compatible releases.

- `campaign.variables` holds writable integers between −1,000,000 and 1,000,000. In text, `{sent}` displays the current value. A campaign supports 128 variables including read-only inputs.
- List option IDs in `campaign.inputs` to read current settings. Toggles become 0 or 1. A slider keeps its value. A select becomes the zero-based index of its choice. Keep select order stable.
- The player saves the scene, page, decisions, level positions and last processed native event by local profile, pack ID and `revision`. Reopening a compatible pack restores saved variables by name. New variables start at their defaults. A new revision starts a separate checkpoint. Keep the old revision when changing dialogue or adding compatible scenes.
- Story progress and native quest results are distinct. Disabling, restoring or restarting a story does not refund stamina, remove items or reset first-clear rewards. Changing a revision does not give a quest a new native ID.
- Local backups can include `external-checkpoints.json` for matching profiles. Keep the mod ZIP separately. Restore the matching profile and enable the same pack and revision. This works without embedding executable plugins in a save.

## Actions and events

Use up to 512 named `actions` and 256 `events`. An event has `on` and `action`. An optional `scene` filters the source. Handlers run in declaration order until one requests a scene change, closes the story or starts a fight.

| Event | Useful fields | Typical use |
| --- | --- | --- |
| `begin` | Opening scene | Initialize from the player's options |
| `enter` | `scene` | Update state on entry. An ordinary resume skips this step. |
| `choice` | `scene`, `target` scene | Record a decision or open a confirmation |
| `questStart`, `victory`, `defeat`, `retreat` | Optional `quest` ID or encounter name | Process a recorded native event on return or next open |

A native event journal retains the last 512 events for a profile. Guard handlers with the expected phase so retries cannot repeat a story award. Use a choice, labeled prompt or button for `battle`. An automatic trigger, timer or another quest result cannot launch one.

1. `when` tests all listed variables. Write `{"phase":2,"count":{"min":1,"max":4}}` for exact and inclusive range checks. `guard` is a formula and must evaluate to a nonzero value.
2. Assign literals with `set`, increment with `add`, or compute with `calc`. A variable may appear only once in those three maps together. All formulas in one action read the same starting values. An action allows 16 calculations.
3. `run` calls up to 16 other actions in order. Each sees previous writes and checks its own conditions. These calls can only change variables and cannot call more actions.
4. `goto` selects a scene, `suspend` closes the story with a checkpoint, and `finish` completes it. Use `goto` alongside `battle` for a safe retry scene if the player cancels the confirmation. A result action can then send the player to the next scene.

Formulas use integer literals, variables, parentheses, arithmetic (`+ - * / %`), comparisons (`== != < <= > >=`), logic (`! && ||`), `abs(x)`, `min(x,y)`, `max(x,y)`, `clamp(x,lo,hi)` and `pick(condition,yes,no)`. Use braces around names containing a hyphen. Results saturate at ±1,000,000. Division truncates toward zero. Division or remainder by zero produces zero. Each formula has at most 512 characters. The compiler rejects unknown names, unbounded calls and unsupported expressions.

```json
{
  "pour": {
    "guard":"a > 0 && b < capacity",
    "calc":{"a":"a - min(a, capacity-b)", "b":"min(capacity, a+b)"},
    "add":{"moves":1},
    "run":["measure"]
  },
  "measure": {"calc":{"ready":"a == goal"}}
}
```

The example above is an `actions` fragment. Declare `a`, `b`, `capacity`, `moves`, `ready` and `goal` in `variables`.

## Screens and controls

Use the [ordinary scene format](external-mods.md) for text, portraits, dialogue, music and walking routes. A campaign adds `widgets` and `timers` to a scene. Set `layout` to `custom` and `text` to `""` for a full-screen puzzle or journal. A custom screen needs widgets and omits ordinary choices, a walking route and a level. A level can overlay objective text and controls.

The virtual canvas is 1280 × 720. Widget `rect` is `[left,top,width,height]` in pixels. Layers are drawn in order. Each screen supports 64 widgets and 32 timers. Use `#RRGGBB` or `#RRGGBBAA` and an optional `when` state condition.

| Widget `type` | Required content or useful fields |
| --- | --- |
| `panel` | `color` fills a rectangle |
| `label` | `text`, `color`, `size` (10–120) and `align` (`left`, `center`, `right`) |
| `image` | `image` names a packaged image file |
| `meter` | `value` names a variable or input. Set `max`, `color` and `background`. |
| `button` | `text` and `action`. Set `background` and optionally `bind` to a unique number from 1 to 9. |

A button must be at least 36 × 36. Keep buttons apart even when different conditions show them. Leave space for Back at x 1091–1242, y 36–73. Tap or click a button, use its number or navigate the available controls. A timer has `afterMs` (100–3,600,000), `action` and optional `repeat`. Use at least 500 ms for a timed transition.

## Build an original level

The player renders an orthographic 3D view. Navigation uses the XZ plane. Set a scene's `level` to an object like this one, with `keeper`, `buoy` and `pier` already declared in `campaign.models`. Use `widgets` for objectives and `triggers` for interactions.

```json
{
  "bounds":[-7,-4,7,4],
  "spawn":[-5,0],
  "player":"keeper",
  "speed":4,
  "sky":"#526D74",
  "fog":"#A1B7A8",
  "blockers":[[-1,-4,1,-1],[-1,1,1,4]],
  "cameras":[
    {"when":{"phase":2},"target":[5,0],"yaw":-15,"pitch":25,"span":7,"ease":0.8},
    {"yaw":15,"pitch":35,"span":10}
  ],
  "actors":[
    {"model":"pier","at":[0,-0.2,0]},
    {"id":"guide","model":"buoy","at":[-4,0,1],"shadow":0.3,
     "orders":[{"move":"follow","distance":1.2,"when":{"phase":1}},{"move":"hold"}]}
  ],
  "triggers":[{"at":[5,0],"label":"Ring the bell","radius":1.5,"action":"ring"}]
}
```

- Set `bounds` and each blocker as `[minX,minZ,maxX,maxZ]`. The floor model is visual. Author the walkable bounds separately. Make sure the spawn, mobile actors and patrol points are walkable, and test routes on both sides of narrow passages.
- Place actors with `at:[x,y,z]`, `model`, `yaw`, `scale`, `shadow` and optional `when`. Give moving actors stable IDs. Up to 512 actors, 128 blockers and 128 triggers can share a level. Movement speed ranges from 0.1 to 30 units per second.
- A mobile actor can have up to 16 ordered instructions. Put specific `when` conditions first. Choose `hold`, `follow`, `flee` or `patrol`. For a patrol set the actor's `path` to at most 64 XZ points. Use `distance` for separation. An order can fire a non-battle `action` after spending `intervalMs` within `radius` of the player with a clear path. Guard actions that should only fire once.
- A trigger has an XZ point, a `radius`, an `action` and optional `when`. A `label` makes it an interaction. Omit it for an automatic proximity trigger. In a level use WASD or arrows to move, Shift to walk slowly, Enter to interact, Tab for controls and Esc to leave. Tapping a location starts a route. A controller can move and select.
- Use 1–16 camera views with the unconditional fallback last. `target` fixes the center at an XZ point. Omit it for character tracking. `yaw` and `pitch` are degrees, `span` controls framing and `ease` controls the transition. A level uses these authored views independently of the regular field camera.

### Models and animation

Each model contains 1–256 parts. Available shapes are `box`, `cylinder`, `cone`, `orb` and `mesh`. Supply opaque `color` in `#RRGGBB`. Set `at`, `size`, `rotate`, `lit` and optional `motion` (`still`, `bob`, `spin`, `step`, `swing`), `amount` and `rate`. A campaign holds up to 256 models. The level limit is 60,000 triangles including repeated instances and the player.

For moving joints, give the parent an `id`, declare it first and use that ID as the child's `parent`. Set `pivot` and add 2–64 `frames` containing a `phase` and optional `at` and `rotate` offsets. Start at 0. Increase phase strictly and leave the last phase below 1 to wrap to the first. Use a nonzero `rate`. The default `cycle` is `time`. Use `distance` to drive a stride by distance traveled and `idle` to fade a resting loop out as the character moves.

```json
[
  {"id":"clapper","shape":"cylinder","at":[0,1.3,0],"size":[0.05,0.4,0.05],
   "pivot":[0,0.2,0],"color":"#9C7339","rate":1.25,
   "frames":[{"phase":0,"rotate":[0,0,-18]},{"phase":0.5,"rotate":[0,0,18]}]},
  {"parent":"clapper","shape":"orb","at":[0,-0.2,0],"size":[0.1,0.1,0.1],"color":"#EAC364"}
]
```

A mesh has up to 8,192 vertices and 12,000 triangle faces. A face is three zero-based indices. A `texture` names a PNG with one `uv` pair per vertex. Each PNG is at most 1024 × 1024 and 8 MiB. The campaign allows 32 texture names and four megapixels in total.

Convert an original OBJ into parts with [mod_mesh.py](../build/mod_mesh.py). Supply an MTL explicitly for `Kd` colors and `map_Kd` textures. Put the referenced PNGs beside the resulting manifest. Use `--up z` for a Z-up export. The converter triangulates simple polygons and separates UV seams. It does not import skeletal animation, physics or a Unity scene.

```sh
python build/mod_mesh.py pier.obj -m pier.mtl --scale 0.01 -o parts.json
python build/mod_mesh.py pier.obj -m pier.mtl --scale 0.01 --manifest my-pack/mod.json --model pier -o updated.json
```

The second command produces a complete candidate manifest. Check the result, use it as the pack's `mod.json` and run the normal ZIP builder.

## Native encounters

Add one `encounters` object beside `campaign`. The compiler inserts a new chapter, quest, scene, wave, opponent deck and reward records in the game's normal tables. Existing game IDs still identify the scenery, equipment, battle animations and music. In the example below, a new enemy configuration and an existing NPC fight together in one wave.

```json
{
  "chapter": 9582,
  "opponents": {
    "watch": {"id":9582001, "costume":102000502, "loadout":289, "level":2650}
  },
  "quests": {
    "sluice": {
      "quest":928201, "title":"The Sluice", "background":34004, "music":4041,
      "force":2600, "attributeGroup":1, "waves":[["@watch",1]],
      "clear":{"gold":25}, "firstClear":[{"type":"gems","count":10}]
    }
  }
}
```

The IDs above are illustrative. Pick unused IDs for a new pack and test against the intended edition. The first listed quest supplies the sequence ID and main card. Each quest reserves the battle and deck number equal to `quest`, a scene numbered `quest * 10 + 1`, a first-clear group when used, and numbers `quest * 10 + 1` and `quest * 10 + 2` for additional waves in the battle and deck tables. Keep quest IDs from 1 to 214,748,363.

- Define 1–24 fights. Each has a `title`, recommended `force`, `background`, and 1–3 `waves` of 1–3 opponents. Optional fields include `stamina`, `schedule`, `attributeGroup`, `musicGroup`, `music`, `stem`, `camera` and `point`. The attribute group controls the element shown on the card. Make it agree with the encounter.
- An ordinary wave member is an existing `BattleNpcDeckCharacterUuid` for NPC 1. Use `@name` for a new definition. The definition's `id` must be new. Supply an enemy costume, `level`, and a `loadout` using an existing `BattleNpcWeaponUuid` for NPC 1. Set `boss` for a boss. Every named opponent must be used. Up to 64 are permitted.
- `clear` supports `gold`, `userExp`, `characterExp` and `costumeExp`. `firstClear` accepts up to eight distinct rewards. Use `type` and `count` for `gems`. An `item`, `material`, `costume`, `weapon` or `companion` also needs an installed `id`. Equipment and companions have count 1. Rewards use the native grant path, including applicable gameplay rules.
- Point a campaign action's `battle` to a quest name such as `"sluice"`. Every generated encounter needs an action. To target an existing encounter instead, supply `{"chapter":123,"quest":456}` with real IDs and omit the title. A named encounter belongs to the chapter that created it.
- Give the player an explicit way to cancel, retreat, retry and leave. A typical flow is `choice → battle → victory → goto`. The matching result can return to the story after Done, including consecutive retries. Opening a different quest, starting a replay without finishing it or explicitly navigating away prevents automatic return. Reopen the card to continue after restarting the game.

Apply validates references including backgrounds, enemy decks, costumes, loadouts and reward IDs. Use the real game to verify that the referenced assets and camera preset exist and look right.

## Battle actions

These optional top-level arrays use the player's real-time battle system. They work inside ordinary supported encounters. Game restrictions on fixed parties and unsupported modes still apply. Use a numeric `quest` or an encounter name to scope each rule or button. Omitting the quest or using zero sets a global default. A `when` toggle can remove individual entries. Quest-specific tactics take precedence over global tactics. A quest-specific button overrides the global button in the same slot.

### Tactics

Each pack allows 64 `battleAI` rules. Put narrower rules first. On each lookup the first matching rule for an actor wins. A global tactic turns on real-time battles. Quest-only tactics can leave other battles unchanged. The following fragment gives the controlled player a target preference and alternates an enemy's attack timing.

```json
[
  {"actor":"player","quest":"sluice","action":"attackAndEvade","target":"weakest","dodgeLead":7},
  {"actor":"enemy","quest":"sluice","state":0,"nextState":1,"windup":45},
  {"actor":"enemy","quest":"sluice","state":1,"nextState":0,"windup":55}
]
```

| Field | Meaning |
| --- | --- |
| `actor` | `player`, `ally` or `enemy` |
| `slot`, `wave`, `every` | Narrow by slot, wave or every Nth action. Zero for slot or wave matches all. |
| `after`, `until` | Start tick inclusive, end tick exclusive |
| `hpAtLeast`, `hpAtMost` | Inclusive health percentage from 1 to 100 |
| `state`, `nextState` | Local actor state from 0 to 255. Start at 0. |
| `recovery`, `windup` | Recovery of 10–1,800 ticks, or enemy attack warning of 10–180 ticks |
| `priority` | Prefer ready allies or enemies with the higher value from −100 to 100 |
| `action` | Player input of `normal`, `attack`, `evade` or `attackAndEvade` |
| `target` | Player targeting of `normal`, `weakest`, `strongest`, `first` or `last` |
| `dodgeLead` | Request a dodge 0–20 ticks ahead with an evade action |

### Techniques

Define extra buttons under `techniques` in your manifest. Up to four different slots can appear in a battle. Players can tap or click a button, press 5–8 for slots 1–4, or aim the desktop controller ring with the right stick and press A or Cross. Real-time combat uses 30 simulation ticks per second at normal speed. A scheduled input can be declined by the game's action rules. A manual action interrupts a sequence.

```json
[
  {"slot":1, "label":"Sidestep", "cooldown":90,
   "steps":[{"input":"evade"},{"at":49,"input":"attack"}]}
]
```

Give each combination of quest and slot one owner. A pack can declare 96 techniques across different quests. Labels allow up to 16 printable characters and 48 UTF-8 bytes. Use 1–16 steps starting at tick 0, with strictly increasing `at` values up to 600 and below the cooldown. Cooldowns range from 10 to 1,800 ticks. Inputs are `attack`, `evade`, `next`, `previous` and `target`.

## Test a release

Run these from an extracted creator kit or the repository. The final command needs a C and C++17 toolchain. On Windows pass `g++.exe` from MinGW.

```sh
python build/native_player/tests/test_workshop.py
python build/native_player/tests/test_mod_mesh.py
python build/native_player/tests/test_mod_server.py
python build/native_player/tests/test_workshop.py --compiler g++
```

The native checks exercise saved choices, failed and repeated quest handoffs, actor movement, navigation, animated geometry, controller and touch actions, timers and camera motion. They generate temporary inputs and run without a project directory. For live data testing see [Gameplay packs](external-gameplay.md).

Before sharing, start from a fresh profile. Leave the level, resume, try every branch, cancel a battle, lose or retreat, win, retry and return to the level. Reopen after a restart. Inspect the results and wallet. Test a compatible upgrade and restore the previous version. Finally disable the pack and verify that the original game entries and built-in preferences still work.
