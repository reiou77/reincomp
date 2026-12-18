"""Run the desktop Content picker and real summon service with disposable fixtures.

Use the prepared Bunker server and Python app from the revision in bunker.lock.json.
No local saves, network server, Unity client or resource library are needed.
"""

import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[1]))
import native_release


def read(path):
    return json.loads(path.read_text(encoding="utf-8"))


def require(condition, what):
    if not condition:
        raise ValueError(what)


def tables(master):
    from android_calendar import read_master
    from tools import dump_masterdata as dump
    toc, blob = read_master(master)
    schemas = dump.load_schemas()
    for key in ("mom_banner", "gacha_medal", "consumable_item", "consumable_item_term", "shop", "shop_item", "shop_item_cell",
                "shop_item_content_possession",
                "shop_item_cell_group", "event_quest_chapter", "event_quest_link"):
        table = "m_" + key
        name, columns = schemas[table]
        rows = dump.decompress_table(blob, *toc[table])
        yield name, dump.rows_to_dicts(rows, columns)


def monthly_shops(region):
    # Global has a second, unreleased copy of the April 2022 exchange.
    april = 98015 if region == "global" else 110
    return [*range(101, 110), april, *range(111, 119)]


def check_mama_medals(data, region):
    at = 1_893_456_000_000  # 2030, past all original exchange windows
    shops = {r["ShopId"]: r["SortOrderInShopGroup"] for r in data["EntityMShop"]
             if r["StartDatetime"] <= at < r["EndDatetime"]}
    monthly = [k for k in shops if 101 <= k <= 118 or k == 98015]
    require(sorted(monthly, key=shops.get) == monthly_shops(region), f"{region} monthly Mama Medal shops")
    require(12001 in shops, f"{region} Mama Points exchange closed")
    terms = {r["ConsumableItemTermId"] for r in data["EntityMConsumableItemTerm"]
             if r["StartDatetime"] <= at < r["EndDatetime"]}
    require(terms.issuperset(range(7001, 7019)), f"{region} monthly Mama Medals expired")


def check_calendar_medals(master, region, base):
    import android_calendar as calendar

    def windows(data, table, key):
        return {r[key]: (r["StartDatetime"], r["EndDatetime"]) for r in data[table]}

    original = windows(dict(tables(master)), "EntityMConsumableItemTerm", "ConsumableItemTermId")
    for offset in (0, 280 * calendar.WEEK):
        output = base / ("calendar.bin.e" if offset else "calendar-view.bin.e")
        calendar.build_master(master, output, offset, view=offset == 0)
        data = dict(tables(output))
        shops = windows(data, "EntityMShop", "ShopId")
        terms = windows(data, "EntityMConsumableItemTerm", "ConsumableItemTermId")
        for medal, shop in enumerate(monthly_shops(region), 7001):
            # July 2021 never ran in Global. Both dates become NEVER in replay.
            expected = tuple(t + offset if t < calendar.FOREVER else calendar.NEVER for t in original[medal])
            require(shops[shop] == terms[medal] == expected, f"{region} calendar window for medal {medal}")
        if region == "global":
            require(shops[110] == (calendar.NEVER, calendar.NEVER), "duplicate April exchange in calendar")
        yield output


def check_everything(data, region, tickets):
    check_mama_medals(data, region)
    at = 1_893_456_000_000

    def active(table, field):
        return {row[field] for row in data["EntityM" + table] if row["StartDatetime"] <= at < row["EndDatetime"]}

    chapters = active("EventQuestChapter", "EventQuestChapterId")
    require({400030, 400031, 400032, 400048, 400049, 400050} <= chapters, "missing crossover quests")
    require((400001 in chapters) == (region == "jp"), "wrong regional bonus quests")
    require({584, 585, 587} <= chapters and not chapters.intersection({512, 522, 542, 572}), "duplicate Records")
    shops = active("Shop", "ShopId")
    require({6055, 6062, 6077, 6081, 6105} <= shops, "missing standalone medal shops")
    require(not shops.intersection({3001, 4001, 6002, 10001}), "duplicate medal shops")
    valid = active("ConsumableItemTerm", "ConsumableItemTermId")
    terms = {row["ConsumableItemId"]: row["ConsumableItemTermId"] for row in data["EntityMConsumableItem"]}
    require(all(terms.get(i) in valid for i in tickets), "expired summon ticket")
    rewards = {(r["ShopItemId"], r["PossessionId"]) for r in data["EntityMShopItemContentPossession"]}
    require({(600705, 7001), (601005, 7003), (604105, 7015), (604308, 7015), (604608, 7016),
             (604808, 7017), (610101, 6072), (300065, 242), (300066, 9001), (609703, 35)} <= rewards,
            "missing restored rewards or accessibility exchanges")


def verify(args, work):
    source = args.server.resolve()
    env = dict(os.environ, GOWORK="off", PYTHONDONTWRITEBYTECODE="1")
    for key in ("REINCOMP_TEST_PICKER", "REINCOMP_TEST_SUMMONS", "REINCOMP_TEST_EXCHANGES_OFF", "REINCOMP_TEST_REGION"):
        env.pop(key, None)
    overlay = work / "test-overlay.json"
    mods = native_release.server_overlay(source, work)
    mods.update(native_release.overview_overlay(source, work))
    mods[source / "internal/service/reincomp_content_test.go"] = HERE / "everything_test.go"
    mods[source / "internal/questflow/reincomp_calendar_test.go"] = HERE / "calendar_test.go"
    mods[source / "internal/gacha/bunker_variation_test.go"] = HERE / "bunker_variation_test.go"
    mods[source / "mobile/overview/reincomp_content_test.go"] = HERE / "overview_test.go"
    overlay.write_text(json.dumps({"Replace": {str(k): str(v) for k, v in mods.items()}}), encoding="utf-8")
    app = work / "app"
    shutil.copytree(args.app, app, ignore=shutil.ignore_patterns("__pycache__", "*.pyc"))
    native_release.prepare_desktop_app(app)
    native_release.prepare_desktop_app(app)
    if args.packages:
        sys.path.insert(0, str(args.packages.resolve()))
    sys.path[:0] = [str(app), str(native_release.ROOT / "recompiler/web"), str(app / "patcher")]
    import android_content as content
    import android_patcher as patcher
    from game_regions import PROFILES
    from master_digest import table_digest
    from patcher.patch_masterdata import parse_id_list
    from web import config

    events = read(source / "internal/masterdata/summon_events.json")["events"]
    tickets = {ticket for event in events for ticket in event["tickets"]} | {6064, 6069, 6072}
    defaults = native_release.NATIVE / "everything.json"
    overview_defaults = native_release.NATIVE / "overview.json"
    generated = {}
    profiles = {}

    def tests(master, action, *other, **settings):
        # Bunker 2.1 moved these tests from the desktop overlay to the shared server.
        # Go exits successfully even if a pattern matched no tests or a fixture was skipped.
        required = [f"Test{suite}Summon{action}" for suite in ("Regional", "Desktop")]
        pattern = "^(" + "|".join([*required, *other]) + ")$"
        result = subprocess.run([args.go, "test", "-json", "-overlay=" + str(overlay), "-count=1", "-run", pattern,
                                 "./internal/masterdata", "./internal/gacha", "./internal/service"],
                                cwd=source, stdout=subprocess.PIPE, env=dict(env, BUNKER_TEST_MASTER=str(master.resolve()), **settings))
        passed = set()
        for line in result.stdout.splitlines():
            event = json.loads(line)
            if event["Action"] == "pass":
                passed.add(event.get("Test"))
            if result.returncode and "Output" in event:
                sys.stderr.write(event["Output"])
        result.check_returncode()
        require(passed.intersection(required), f"No summon {action} test passed")

    rules = read(app / "desktop_japanese.json")
    expected = {r.get("home") or content.SUMMON_KEY + r["id"]: r["id"] for r in rules}
    homes = {key for key in expected if key < content.SUMMON_KEY}
    require(len(expected) == 26 and len(homes) == 10, "expected 10 homes plus 16 separate offers")
    event_data = read(HERE / "notice_events.json")
    linked = {r["id"]: event_data[r["asset"]]["chapter"] for r in rules
              if event_data.get(r["asset"], {}).get("exchange")}
    require(linked == {9100010: 503, 9100030: 505}, "unexpected event pairings")

    def picker(region, master):
        base = work / region
        base.mkdir()
        tests(master, "Isolation", "TestJapanese.*", "TestContentRerunWindows", "TestClosedRerunsStillOffered",
              REINCOMP_TEST_PICKER=str(base / "state"), REINCOMP_TEST_REGION=region)
        config.DATA_DIR, config.GAME_DB_PATH = base, base / "state/game.db"
        config.MASTERDATA_DIR, config.NAMES_DIR, config.REVISIONS_DIR = base / "masterdata", base / "names", base / "revisions"
        config.MASTERDATA_DIR.mkdir()
        config.NAMES_DIR.mkdir()
        for name, rows in tables(master):
            (config.MASTERDATA_DIR / (name + "Table.json")).write_text(json.dumps(rows), encoding="utf-8")
        # Test both fresh installs and the regional config cached by older builds.
        cfg = patcher.get_config()
        previous = patcher._regional_banners(read(app / "patcher/config.json"))
        path = patcher.folder() / "config.json"
        path.write_text(json.dumps(previous), encoding="utf-8")
        require(patcher.get_config() == cfg, f"{region} preset upgrade")
        require(read(path) == cfg == patcher.get_config(), f"{region} monthly shops changed on reload")
        monthly = {**previous, "SHOPS_EXTRA": previous["SHOPS_EXTRA"] + ", " + ", ".join(map(str, monthly_shops(region))),
                   "CONSUMABLES_ALL": [k for k in previous["CONSUMABLES_ALL"] if k != "CONSUMABLES_TERM_MAMA"]}
        path.write_text(json.dumps(monthly), encoding="utf-8")
        require(patcher.get_config() == cfg, f"{region} migration from monthly exchanges")
        excluded = set(content.ids(previous, "CONSUMABLES_ALL")) - set(range(7001, 7019)) - tickets
        require(set(content.ids(cfg, "CONSUMABLES_ALL")) == excluded, f"{region} consumable exclusions")
        manual = {**previous, "SHOPS_EXTRA": "12001"}
        path.write_text(json.dumps(manual), encoding="utf-8")
        require(patcher.get_config() == manual, f"{region} overwrote custom shop list")
        path.write_text(json.dumps(cfg), encoding="utf-8")
        preset = patch(region + "-preset", master, patcher.arguments("Clear", cfg))
        check_mama_medals(dict(tables(preset)), region)
        view, calendar_master = check_calendar_medals(master, region, base)
        for calendar_file in (view, calendar_master):
            subprocess.run([args.go, "test", "-overlay=" + str(overlay), "-count=1", "-run",
                            "^Test(Calendar(AutomataMedals|EventRewards|VariationBoxes)|VariationCompanionAndDuplicate)$",
                            "./internal/questflow", "./internal/gacha"],
                           cwd=source, check=True, env=dict(env, REINCOMP_TEST_CALENDAR=str(calendar_file),
                                                          REINCOMP_CALENDAR_REGION=region))
        arguments = content.arguments(content.everything(), cfg)
        generated[region] = {k[2:].replace("-", "_"): v.replace(" ", "") for k, v in zip(arguments[::2], arguments[1::2])}
        everything = patch(region + "-everything", master, arguments)
        check_everything(dict(tables(everything)), region, tickets)
        # The service must finish publishing its regional summon list before
        # Overview can calculate the selection used by a manual Apply.
        overview = base / "overview"
        (overview / "patcher").mkdir(parents=True)
        shutil.copyfile(path, overview / "patcher/config.json")
        tests(everything, "Everything", REINCOMP_TEST_OVERVIEW=str(overview))
        require((overview / "summon-list.json").is_file(), f"{region} missing Overview catalogue")
        subprocess.run([args.go, "test", "-overlay=" + str(overlay), "-count=1", "-run", "^TestBuilderOverview$",
                        "./mobile/overview"], cwd=source, check=True,
                       env=dict(env, BUNKER_TEST_MASTER=str(everything), REINCOMP_TEST_ORIGINAL=str(master.resolve()),
                                REINCOMP_TEST_OVERVIEW=str(overview), REINCOMP_WRITE_DEFAULTS=str(int(args.write_defaults))))
        profiles[region] = read(overview / "profile.json")
        profiles[region]["selection"] = {"choices": content.everything(),
                                         "server": content.server_choice(content.everything(), cfg)}
        require(profiles[region]["summons"] == content.counts(content.everything(), cfg)["summons"][0],
                f"{region} Overview counts unselected summons")
        if not args.write_defaults:
            require(profiles[region] == read(overview_defaults)[region], f"{region} stale Overview catalogue")
            require(generated[region] == read(defaults)[region], f"{region} stale builder preset")
            built = patch(region + "-builder", master, [])
            require(built.read_bytes() == everything.read_bytes(), f"{region} builder differs from Everything open")
            require(table_digest(built.read_bytes()) == PROFILES[region]["masterTablesSHA256"],
                    f"{region} builder master changed")
            # The server catalogue isn't available during some startup migrations.
            shutil.copyfile(master, patcher.folder() / "origin.bin.e")
            config.find_master_data_bin = lambda: built
            require(patcher.current_choices(cfg) == (content.everything(), True), f"{region} initial mode")
            active = patcher.folder() / "active.json"
            server = config.GAME_DB_PATH.parent / "content.json"
            for existing in (active, server, server.with_name("calendar.json")):
                existing.write_bytes(b"{}")
                require(not patcher.register_builder() and existing.read_bytes() == b"{}",
                        f"{region} replaced existing {existing.name}")
                existing.unlink()
                require(not active.exists() and not server.exists(), f"{region} partial registration")
            require(patcher.register_builder() and not patcher.register_builder(), f"{region} registration")
            require(read(active) == {"label": patcher.CUSTOM, "choices": content.everything(),
                                     "sha256": hashlib.sha256(built.read_bytes()).hexdigest()},
                    f"{region} wrong installed preset")
            require(read(server) == profiles[region]["selection"]["server"] and not patcher.master_history(),
                    f"{region} wrong server selection or unexpected snapshot")
            saved = read(active)
            installed = built.stat().st_mtime_ns
            patcher.apply_choices(content.everything(), cfg)
            patcher.apply_preset("Full", cfg)
            require(read(active) == saved and read(server) == profiles[region]["selection"]["server"],
                    f"{region} preset selection changed after Apply")
            require(built.stat().st_mtime_ns == installed and not patcher.master_history(),
                    f"{region} identical Apply replaced the master or saved a duplicate")
            active.unlink()
            server.unlink()
            config.find_master_data_bin = lambda: master
            require(not patcher.register_builder(), f"{region} registered original master")
            require(not patcher.current_choices(cfg)[1], f"{region} unmodified import labelled Everything")
            listing = config.GAME_DB_PATH.parent / "summon-list.json"
            listing.rename(base / "saved-list.json")
            # Replay drops two JP homes. Returning to Everything must restore
            # their original IDs, rather than using the last replay catalogue.
            banners = config.MASTERDATA_DIR / "EntityMMomBannerTable.json"
            saved_banners = banners.read_bytes()
            replay = dict(tables(calendar_master))["EntityMMomBanner"]
            banners.write_text(json.dumps(replay), encoding="utf-8")
            early = patch(region + "-early", master, content.arguments(content.everything(), cfg))
            require(early.read_bytes() == built.read_bytes(), f"{region} early preset changed banners")
            banners.write_bytes(saved_banners)
            (base / "saved-list.json").rename(listing)
            (patcher.folder() / "origin.bin.e").unlink()
        offers = content.japanese_campaigns()
        require(offers == (expected if region == "global" else {}), f"{region} offers")
        rows = content.catalogue(cfg)["summons"]
        require({r["id"]: r["destination"] for r in rows if r.get("japanese")} == offers, "picker mapping")
        require({r["destination"]: r["record"] for r in rows if "record" in r}
                == (linked if region == "global" else {}), "wrong regional Record pairings")
        require(all(r["name"].startswith("JP only · ") for r in rows if r.get("japanese")), "JP only labels")
        require(len(rows) == (538 if region == "global" else 497), "unexpected picker size")
        return cfg, [r["id"] for r in rows]

    def patch(name, master, arguments):
        result = work / (name + ".bin.e")
        subprocess.run([sys.executable, "-B", str(app / "patcher/patch_masterdata.py"),
                        "--input", str(master), "--output", str(result), *arguments],
                       check=True, env=env, stdout=subprocess.DEVNULL)
        return result

    cfg, ids = picker("global", args.master)
    require(not homes.intersection(parse_id_list(content.all_home_ids(cfg))), "optional home in Everything")
    require("japanese" not in content.server_choice(content.everything(), cfg)["summons"], "implicit consent")
    require(content.counts(content.everything(), cfg)["summons"] == (512, 538), "wrong default count")

    def choice(selection, shops=True, all_events=False):
        c = content.everything() if all_events else content.story_only()
        c["summons"] = {"mode": "choose", "ids": selection}
        c["shops"]["summons"] = shops
        return content.normal(c, cfg)

    for key, dest in expected.items():
        s = content.server_choice(choice([key]), cfg)["summons"]
        require(s.get("japanese") == [dest] and dest in s["open"], f"wrong consent for {key}")

    def patch_choices(name, selected):
        return patch(name, args.master, content.arguments(selected, cfg))

    stock = dict(tables(patch_choices("stock", content.everything())))
    check_mama_medals(stock, "global")
    opened = dict(tables(patch_choices("all", choice(ids, all_events=True))))
    for key in ("EntityMShop", "EntityMGachaMedal", "EntityMEventQuestChapter", "EntityMEventQuestLink"):
        require(stock[key] == opened[key], "unexpected change in " + key)
    def standard(data):
        return [row for row in data["EntityMMomBanner"] if row["MomBannerId"] not in homes]
    require(standard(stock) == standard(opened), "non-optional home rows changed")
    # Global's final Record chapters use tiered medals and different shops
    # from the early Japanese notices. The two shop switches are independent.
    records = {r["record"]: r["recordShop"] for r in rules if r.get("record")}
    require(records == {503: 6086, 505: 6088}, "wrong Global Record shops")
    links = {row["EventQuestLinkId"]: row for row in stock["EntityMEventQuestLink"]}
    chapters = {row["EventQuestChapterId"]: row for row in stock["EntityMEventQuestChapter"]}
    for chapter, shop in records.items():
        link = links[chapters[chapter]["EventQuestLinkId"]]
        require((link["DestinationDomainType"], link["DestinationDomainId"]) == (3, shop),
                f"quest shortcut does not lead to Record exchange {shop}")
        require(content.paired_shops(cfg, "record", "SHOPS_EVENT", [chapter]) == [shop],
                f"wrong Record exchange for chapter {chapter}")

    for shops in (True, False):
        chosen = choice([*expected, 365, 477], shops)
        chosen["record"] = {"mode": "choose", "ids": sorted(linked.values())}
        chosen["shops"]["record"] = not shops
        target = patch_choices("exchanges-" + str(shops), chosen)
        snapshot = dict(tables(target))
        check_mama_medals(snapshot, "global")
        # 2030 is after the original windows and inside the Content extension.
        at = 1_893_456_000_000
        active = {row["ShopId"] for row in snapshot["EntityMShop"]
                  if row["StartDatetime"] <= at < row["EndDatetime"]}
        require(set(records.values()) & active == (set() if shops else set(records.values())),
                "Record shop switch did not control the two rerun exchanges")
        require(not active.intersection({10001, 6002}), "opened an obsolete event exchange")
        chapters = {row["EventQuestChapterId"] for row in snapshot["EntityMEventQuestChapter"]
                    if row["StartDatetime"] <= at < row["EndDatetime"]}
        require(records.keys() <= chapters, "Record chapter closed with its shop")
        sidecar = work / "content.json"
        sidecar.write_text(json.dumps(content.server_choice(chosen, cfg)), encoding="utf-8")
        tests(target, "Service", REINCOMP_TEST_SUMMONS=str(sidecar),
              REINCOMP_TEST_EXCHANGES_OFF="" if shops else "1")
    if args.jp:
        picker("jp", args.jp)
        config.GAME_DB_PATH = work / "global/state/game.db"
        require(not content.japanese_campaigns(), "stale Global catalog applied on JP")
    if args.write_defaults:
        defaults.write_text(json.dumps(generated, indent=2) + "\n", encoding="utf-8", newline="\n")
        overview_defaults.write_text(json.dumps(profiles, indent=2) + "\n", encoding="utf-8", newline="\n")
        print("Regenerated builder presets. Rebuild the kit and verify the regional fingerprints.")
    else:
        print("Verified builder parity, Overview, calendar isolation, picker mappings, rates, draws, bonuses and exchanges.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--server", type=Path, required=True)
    parser.add_argument("--app", type=Path, required=True, help="prepared android/app/src/main/python or desktop pods/app")
    parser.add_argument("--master", type=Path, required=True, help="unpatched Global master")
    parser.add_argument("--jp", type=Path, help="unpatched Japanese master for the regional checks")
    parser.add_argument("--packages", type=Path, help="optional directory of Bunker Python dependencies")
    parser.add_argument("--go", default="go")
    parser.add_argument("--write-defaults", action="store_true", help="export the regional presets and Overview catalogues")
    args = parser.parse_args()
    if args.write_defaults and not args.jp:
        parser.error("--write-defaults requires --jp")
    with tempfile.TemporaryDirectory(prefix="summon-qa-") as temp:
        verify(args, Path(temp).resolve())


if __name__ == "__main__":
    main()
