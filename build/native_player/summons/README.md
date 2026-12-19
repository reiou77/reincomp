# Optional JP only summons on Global desktop

The desktop builder applies these overlays to the Bunker revision in [bunker.lock.json](../../../bunker.lock.json). Both server builds use the same rules. The prepared Pod Programs app gets a copy of [japanese.json](japanese.json) as `desktop_japanese.json`. An explicitly supplied prebuilt server must include the matching changes.

## Selection

The 26 approved assets are listed one by one. A home mapping must match the Global home ID, summon destination and art together. Ten entries reuse Global homes. Three already have catalog entries and seven need a rule. The remaining sixteen have independent destinations and no historical Global dates. The server publishes the valid mappings in `summon-list.json`, including closed entries.

With calendar replay off, open **Content → Summons → Filters → JP only**. Select **Show only** to browse the 26 additions or **Hide** to leave them out of the results. These view settings and **Clear filters** leave the open campaigns unchanged.

Use **Choose** to check individual campaigns or select all 26. Press **Done** and **Show results** to update the draft, then review and apply the changes. Canceling Filters discards pending choices. The normal Everything preset leaves these campaigns off.

Selecting **Abstract Soldier Summons** (Lars) also checks **Record: Valley of Light**. Selecting **Abstract Exile Summons** (Rion) checks **Record: City of Discontent**. The picker shows both changes in Review. Undo reverses them together. Clearing a summon in the same draft only removes a Record that the draft selected automatically. Already selected events stay open and you can edit Record choices separately. Existing saved selections are unchanged until edited.

In Classic, use **Content Patcher → Summons → Choose → JP only**. The same two summons select their Records. The note above the tiles shows the event and exchange status. Use the checkbox under **Record events** to change its shops. Switching layouts keeps your saved choices.

The **Record events** switch in **Shops** controls these two exchanges independently of the summon exchange switch. The Global quests award the medals. With Record shops enabled, the two exchanges offer these pairs.

| Record event | Exchange cost | Rewards |
| --- | --- | --- |
| Valley of Light | 200 Bronze Valley of Light Medals | Argo (Guardian Traveler) and Spear of Freezing Mist |
| City of Discontent | 200 Bronze City of Discontent Medals | Dimos (Guardian Gunman) and Serene Handgun |

Turning **Record events** off in Shops leaves the selected quests open. Their **Exchange** shortcut can still lead to the ordinary Medals store. The two event shops stay closed. While the corresponding JP only summon is selected, the server rejects a cached purchase for a closed Record shop before spending any medals. Turning Record shops back on lets players spend medals they already earned.

A standalone picker key is 100,000,000 plus its destination. The server requires a patched Global master, the explicit selection in both `summons.open` and `summons.japanese` in `content.json`, and an open home when one is assigned. The Japanese master keeps its own campaigns. Calendar replay does not install the optional rules.

For reruns 159 and 414 the calendar-off calculation honors Content's explicit open or closed end. Original data and replay still derive their windows from medal conversion. Disabled exchanges do not award unusable medals.

The picker and details show the active server rules. Some prices, pools and limits use desktop defaults where historical records are incomplete. #85 features Fire weapons and #160 limits its guaranteed slot to Fire. Water Vol. 1 includes Machine Axe from Global's earlier Water pool to cover the advertised 2H category without adding a 4★ character. New Year's Vol. 3 has no medal payout or shop because the original exchange could not be verified.

Unity's basic carousel needs at least two pages. Image-only campaigns include an example from their pool, and single-card campaigns without an image also show the paired weapon. Only the featured list controls pickup labels. The service tests check that every example is obtainable and every advertised weapon type has a positive rate.

## Local verification

Use the prepared Bunker app and Go source, the original masters and the same Python packages used by Pod Programs. The test runner creates a temporary app copy, Go overlay and test characters.

```sh
python -B build/native_player/summons/verify.py \
  --server /path/to/bunker/server \
  --app /path/to/bunker/android/app/src/main/python \
  --master /path/to/20240404193219.bin.e \
  --jp /path/to/20240405123139.bin.e \
  --packages /path/to/pods/packages
```

The runner checks the real first-run picker list, each selection, the ordinary home and shop rows, stale cross-region settings, calendar behavior and the draw service with exchanges enabled and disabled. It follows the Record shortcuts to their shops, checks each quest's bronze drop and attempts both purchases with enough medals on separate test profiles. A closed exchange must leave the balance, stock and inventory unchanged. It requires Go and Git. Provide `--go` if Go is outside PATH. The Japanese master is optional for a Global-only test.

### Fresh builds and Everything open

The standalone patcher runs before the server can publish its summon catalogue.
[everything.json](../everything.json) stores the arguments produced by the picker
for each verified regional master. The build embeds them in the standalone script
used by the desktop kits and integrated mobile builds. Explicit patcher options
and other input files bypass these defaults.

The same verification run uses the server's summon list and the regional
picker configuration to generate [overview.json](../overview.json). This
includes the exact picker choices and server selection to record on a verified
first launch. Desktop tools and both integrated mobile launchers preserve
existing calendars, imports and saved selections. Overview can show the
regional counts and banner before the server and editor have generated their
catalogues. Its usual date, display order and artwork rules choose the banner.
The default counts are 512 summons and 124 events on Global, and 497 summons
and 138 events on Japanese. Global's 26 optional offers require an explicit
selection.

When changing the preset or the pinned server catalogue, run the command above
with both original masters and `--write-defaults` to regenerate both files. Check
the resulting changes, rebuild both masters in the kit's Pyodide and update the
byte and table fingerprints in [regions.json](../../../game/regions.json) and
[build-objects.mjs](../../../recompiler/web/build-objects.mjs). Run the command
again without `--write-defaults` to verify that a fresh build, the picker and a
return from calendar replay produce the same master. This also compares the
first Overview card with the card after applying Everything open and checks
that both registration paths leave existing choices alone.

## English in-game notices

Use the matching desktop server, original Global revision, Pod name tables and a Global `summon-details.json` with all 26 entries. The notice builder uses the reviewed artwork folder, Pillow, UnityPy and the data extraction tools. Start with Bunker's notice pack 8 as its releases synced it (`bunker-notices-306a4695f28b.zip`) and choose a new output path. Bunker publishes the result as notice pack 9 (`notices-9`), and its 2.4.0 release synced it as the `bunker-notices-3da8ab34420d.zip` that `build/portable_inputs.py` pins.

```sh
python -B build/native_player/summons/pack_notices.py \
  --base /path/to/bunker-notices-306a4695f28b.zip \
  --artwork /path/to/Global-summons-26 \
  --revision /path/to/Global/assets/revisions/0 \
  --tools /path/to/pods/app/tools \
  --names /path/to/pods/names \
  --catalog /path/to/state/summon-details.json \
  --output /path/to/new/notices.zip
```

The output keeps the original 1,250 articles and 495 summon mappings. It adds 26 English articles under `jpOnly`. The server resolves the information button against the active Global catalog and links only to enabled related volumes. With the base pack alone the same button falls back to live details and rates. The optional articles have no original-calendar entries.

Pass the new archive as `--notices` to the Windows release builder or use the standalone staging tool below. An existing Windows test copy can read its cache at `data/assets/notices/notices.zip` ahead of `game/notices.zip`. Keep both copies in sync. On Linux check the link from `.reincomp/resources/notices/notices.zip` to the top-level archive.

The four early quest bonus tables describe their original Japanese runs. The Global client retains its own rerun bonuses. [notice_events.json](notice_events.json) records the exact master filenames, hashes, chapters, eligible characters and costumes, five drop counts per weapon and the separate exchange rewards. For example, the [April 2021 Valley of Light guide](https://dengekionline.com/articles/75749/) shows [Argo](https://dengekionline.com/articles/75749/images/6/) and the [weapon bonus table](https://dengekionline.com/articles/75749/images/3/). To verify the records against local copies of those original masters, run the following check.

```sh
python -B build/native_player/summons/verify_notice_events.py \
  --snapshots /path/to/Japanese/masters \
  --app /path/to/pods/app \
  --packages /path/to/pods/packages
```

## Resource packaging

Build the English bundles separately with the UnityPy version and converter dependencies used by the desktop player. Use the reviewed artwork folder with its `artwork.json` and `Artwork` subdirectory. Keep the original revision unchanged.

```sh
python -B build/native_player/summons/pack_artwork.py \
  --revision /path/to/Global/assets/revisions/0 \
  --artwork /path/to/Global-summons-26 \
  --tools /path/to/pods/app/tools \
  --output /path/to/new-staging-directory
```

The output contains 117 English bundles, a combined `list.bin`, a combined `resources/tag.txt` and the two patch files `summons-index.bin` and `summons-index.json`. Unity uses 24 new tag rows to find the 39 translated panel images. The combined index appends the bundle records and replaces only the `tag.txt` resource record. Existing English assets, altered templates and mismatched tags are rejected. Texture and sprite contents are checked after both desktop conversions.

Add `--japanese /path/to/japanese-artwork` to include the rebuilt Japanese art the client lost. [japanese_artwork.json](japanese_artwork.json) pins each image by size and SHA-256 and names its Japanese template. It contains the Golden Week free summon (`limited_16`, Bunker's 9100016) and the paid-only Abstract Girl summon (`limited_12`, summon 12), both on Japan's calendar loop. The pack then holds seven more bundles and one more panel tag (`ui/gacha/ja/limited_16/appeal`). `summons-index.json` lists them under `japanese`. `limited_12` has no appeal panel, and Bunker draws it in the plain style. Without this art, those two summons show no banner.

The standalone [staging tool](stage_preview.py) accompanies the separate desktop preview ZIP. It reads the original index and tags, verifies the pack and creates a new overlay directory. It accepts a pack with or without the Japanese art, but never only part of it. Use it only with its generated package, as described in that ZIP's README. Use a private copy without hard links to a shared installation. Before releasing, test a disposable client on each target platform with the matching server, picker, English bundles, index and tags.
