# Build your first mod

Keep your working files and exported ZIPs in a project folder outside the player checkout. You can make a story without compiling the game. The player needs External Mods support for the features you use.

## Draw a walkable story

1. Open [Picturebook](../build/picturebook/index.html) in a current browser. You can also run `python build/mod_kit.py ../creator-tools` and open the standalone `Picturebook.html` file it produces. Both work offline and start empty.
2. Choose a landscape painting and a transparent PNG of your character. Use **Path** to trace the ground. Use **Stops** to place an interaction, write the lines and set what happens next.
3. Under **Book**, enter a title, unique mod ID, version and author. Choose **Preview**, play to the end and press **Esc** to edit.
4. Select **Export ZIP** and save it with your project. **Open ZIP** lets you edit it again. See [Walkable picturebooks](picturebooks.md) for artwork sizes, movement and choices.

## Write a story in a text editor

For a dialogue scene, create a project folder beside the checkout and write a UTF-8 file called `mod.json`. Use a JSON object with the following fields.

| Key | What to enter |
| --- | --- |
| `api` | The number `1` |
| `id` | A unique lowercase ID beginning with a letter, up to 48 characters |
| `name`, `author`, `version` | A title, your name and a version string such as `"1.0"` |
| `menu` | An array like `[{"slot":"subquests","title":"Your title","scene":"opening","direct":true}]` |
| `scenes` | An object keyed by scene ID. Start with `{"opening":{"text":"Your opening line."}}` |

For two choices, add `"choices":{"stay":"Stay","leave":"Leave"}` to the opening scene. Add `stay` and `leave` to `scenes`, each with its own `text`. A scene with no choices ends the story. Use [options](external-mods.md#per-mod-options) for settings the player can change in Bunker.

Compress `mod.json` and any referenced media at the root of a ZIP. Alternatively, use Python 3.11 or later from the checkout or extracted creator kit. Replace the paths with your project's location.

```sh
python -m pip install "pydantic>=1.10.17,<3" msgpack
python build/mod_pack.py ../my-story -o ../my-story.zip
python build/mod_pack.py ../my-story.zip
```

The builder checks the same archive against all four importers. You can use the last command on an editor export too.

## Play and update

1. Back up your save. In **Bunker → Pod Programs → External Mods → Import ZIP**, choose the individual project ZIP. Enable it, check its options and **Apply changes**. Restart if prompted.
2. Use a save with Subquests unlocked. In the game open **Quests → Subquests** and select the title. When multiple stories share the entry, open **Side Stories** first. Test every ending and **Exit**.
3. For updates keep the ID and option keys, increase the version, export again and choose **Update files → Apply changes**. Use a new ID for a separate story.

## More tools

- [Add portraits, music and options](external-mods.md) or [choose assets for each platform](portable-mods.md).
- [Build a 3D campaign](portable-campaigns.md) with characters, battles, rewards and touch controls.
- [Change gameplay and camera settings](external-gameplay.md).
- [Program a 3D quest](portable-fields.md) with the shared WebAssembly runtime. [Native plugins](external-mods.md#native-plugins) require a desktop player.
