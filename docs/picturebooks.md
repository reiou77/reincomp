# Make a walkable picturebook

A picturebook is a side-scrolling scene inside **Quests → Subquests**. Draw the map, trace the ground under the character’s feet and place stops where something happens. The player walks, the camera eases in and the game reveals your lines one tap at a time.

## Use the visual editor

Open [the editor](../build/picturebook/index.html) directly in a current browser. For a single portable HTML file, run `python build/mod_kit.py ../creator-tools` from the checkout and open `../creator-tools/Picturebook.html`. The editor works offline. A new book starts with an empty canvas and one stop. Use **Open ZIP** to load your own book or **New** to start over.

1. Under **Art**, choose **Map** or drop your painting onto the canvas. Use a wide PNG or JPEG, preferably 720 pixels high. Choose **Character** for a transparent, right-facing PNG with the feet on its bottom edge. One pose works. For a horizontal strip, set **Frames** to the total number of poses.
2. In **Book**, enter your title, author and a unique mod ID such as `letters-at-dusk`. Bunker uses this ID to recognize future updates. Add an opening hint if you want one.
3. Under **Path**, drag the dots to match the ground. For a fresh path, move one dot to floor level and click **Flatten at selected height**. Tap the line to add a bend, or use **Add point** to place one anywhere. Use **Place start on map** to move the character. Drag the panoramic strip below the scene to reach the far end.
4. Under **Stops**, drag the numbered mark to the object. Choose **Add stop** and tap the painting to place another. In an ordered story, adding a stop to the right of a simple ending moves the finish to the new stop. Existing choices stay with their stop. Check the order using the numbers below the painting.
5. Set **Open when** to examine a marker or read automatically on approach. Write one line per tap and leave a blank line between pages. Set **After reading** to **Keep walking** for intermediate stops. For the last stop, end the story or offer two endings.
6. Use **Preview** to check the walk, camera and choices. Press **Esc** or **Edit** to return. The game supplies the final typeface, timing, markers and audio.
7. **Export ZIP** saves your book. Keep the ZIP and reopen it with **Open ZIP** for more edits. Closing the browser discards unsaved changes. All media stays local.

The editor supports one route, separate interactions and up to two final choices per stop. It opens compatible single-book ZIPs. It limits imports to 96 MiB. Use the manifest directly for multiple rooms, shared conversations, longer branches or [campaign logic](portable-campaigns.md).

## Play it

Use a local Global 3.7.1 player with picturebook support. The player and Bunker’s mod manager both need the update once. Each subsequent story travels as a single ZIP on Windows, Linux, Android and iOS.

1. Back up your save. Open **Bunker → Pod Programs → External Mods → Import ZIP**. Pick the individual mod ZIP. For an update with the same ID, review **Update files**.
2. Enable it. Set any options under its entry, apply changes and return to the game. Restart if prompted. Use a save with Subquests unlocked.
3. Open **Quests → Subquests** and select the title. With several external books enabled, choose **Side Stories** and select the title from the list.
4. Tap the scenery to walk there or drag left or right. Tap a marker to approach and examine it. On desktop, use **A / D** or the arrow keys, **Shift** for a slower walk and **Enter**, **E** or **Space** to examine and read. Use **↑ / ↓** and **Enter** for choices. **Exit** leaves early.

The simple story opens over the current menu and returns there. It costs no stamina and records no quest clear. The player remembers visited stops while the book is open. Reopening starts a new reading. Add a campaign if you need persistent checkpoints.

## Edit the path by hand

Keep your source outside the player repository. After exporting your book, unpack it in its own directory. In `mod.json`, open the scene named in `menu[0].scene`. Its `walk` block describes the layer your character walks across. For a 1920 × 720 map with a rising slope, that block might look like this.

```json
{
  "deck": "map.png",
  "actor": "walker.png",
  "width": 1920,
  "spawn": 200,
  "height": 160,
  "picturebook": {
    "path": [[80, 550], [800, 550], [1100, 485], [1840, 485]]
  },
  "stops": [
    {"x": 670, "label": "Letterbox", "scene": "letter", "cue": {"y": 295}},
    {"x": 1650, "label": "Train", "scene": "train", "cue": {"trigger": "enter"}}
  ]
}
```

Use your own filenames and scene keys. Add `letter` and `train` to `scenes`. To resume walking after the first stop, give the letter scene one choice pointing to your walking scene. The train scene can end the story or offer two choices pointing to separate ending scenes.

Run `python build/mod_pack.py ../my-book -o ../my-book.zip` from the checkout or extracted kit. The [builder instructions](build-a-mod.md) cover dependencies. Check the ZIP before importing it and keep your editable layers separately.

## Drawing and timing reference

Use the top left of the painting as `[0, 0]`. Increasing x moves right. Increasing y moves down. The camera shows 1280 × 720 units at normal zoom. The path is a single line across the painting. It can climb and descend, with one ground height at each x. For a fork, connect to a second walking scene.

| Field | What it controls |
| --- | --- |
| Scene `image` | Optional 1440 × 720 distant view. It scrolls slowly behind the map. |
| `walk.deck` and `width` | Main painting behind the actor. Width is 1280–16384 units. Use transparency to reveal the distant view. |
| `walk.near` | Optional transparent foreground, the same size as the map. It scrolls slightly faster. |
| `walk.actor`, `height`, `frames` | Height of 24–480 units. Use 1–64 equal cells in one row. The first pose is idle. The rest cycle with distance. The player mirrors them for leftward travel. |
| `walk.spawn` | Starting x. All stops and the starting x must lie between the first and last path points. |
| `walk.picturebook.path` | 2–256 integer pairs, strictly increasing in x. Leave at least 40 units at each edge. The player interpolates between points. Use y from 0 to 720. Omit `bounds` or match the endpoints. |
| `picturebook.speed` and `stride` | Speed defaults to 280 units per second. Stride defaults to 128 units per walking cycle. Tune stride to prevent sliding. |
| `picturebook.sequence` | Defaults to true. Only the next unread mark is available. Set false to let people visit unread stops in any order. |
| `picturebook.marker` and `frame` | Optional custom marker and full-screen transparent frame. Omit the marker to use the game’s question and exclamation icons. |
| `walk.stops` | 1–64 stops at distinct x positions. Each needs a label and a valid destination scene. |
| `stop.cue` | Optional `y` sets the marker height. `radius` is the horizontal reach, 16–320 units. `zoom` is 100–150 percent. `trigger` is `tap` or `enter`. |
| `walk.guide` | Name a toggle option to let the player turn the opening hint on or off. The walking scene’s `text` supplies the hint. |
| Scene `music` | Loop a local WAV, OGG or MP3. A stop without music keeps the walk’s track. |

Keep text scenes free of `image` to stay on the painting. One outgoing choice continues automatically after the last line. Two or more display a choice. No choices finish the story. Keep each line short. The game splits long lines and turns the page after five lines at most.

The mod supplies plain text. The updated player draws the authored layers and path, then asks the installed game’s story text controller to play the lines. It reads the picturebook icons and buttons from the game when available. A plain text fallback keeps the story readable if the installed controller is unavailable. Your book can run independently of any existing quest, map or character.
