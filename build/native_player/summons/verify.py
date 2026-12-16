"""Run the desktop Content picker and real summon service with disposable fixtures.

Use the prepared Bunker server and Python app from the revision in bunker.lock.json.
No local saves, network server, Unity client or resource library are needed.
"""

import argparse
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
    for key in ("mom_banner", "gacha_medal", "shop", "shop_item", "shop_item_cell",
                "shop_item_cell_group", "event_quest_chapter", "event_quest_link"):
        table = "m_" + key
        name, columns = schemas[table]
        rows = dump.decompress_table(blob, *toc[table])
        yield name, dump.rows_to_dicts(rows, columns)


def verify(args, work):
    source = args.server.resolve()
    env = dict(os.environ, GOWORK="off", PYTHONDONTWRITEBYTECODE="1")
    for key in ("REINCOMP_TEST_PICKER", "REINCOMP_TEST_SUMMONS", "REINCOMP_TEST_EXCHANGES_OFF", "REINCOMP_TEST_REGION"):
        env.pop(key, None)
    overlay = work / "test-overlay.json"
    mods = native_release.server_overlay(source, work)
    overlay.write_text(json.dumps({"Replace": {str(k): str(v) for k, v in mods.items()}}), encoding="utf-8")
    app = work / "app"
    shutil.copytree(args.app, app, ignore=shutil.ignore_patterns("__pycache__", "*.pyc"))
    native_release.prepare_desktop_app(app)
    native_release.prepare_desktop_app(app)
    if args.packages:
        sys.path.insert(0, str(args.packages.resolve()))
    sys.path.insert(0, str(app))
    import android_content as content
    import android_patcher as patcher
    from patcher.patch_masterdata import parse_id_list
    from web import config

    def tests(master, action, *other, **settings):
        # Bunker 2.1 moved these tests from the desktop overlay to the shared server.
        # Go exits successfully even if a pattern matched no tests or a fixture was skipped.
        required = [f"Test{suite}Summon{action}" for suite in ("Regional", "Desktop")]
        pattern = "^(" + "|".join([*required, *other]) + ")$"
        result = subprocess.run([args.go, "test", "-json", "-overlay=" + str(overlay), "-count=1", "-run", pattern,
                                 "./internal/masterdata", "./internal/gacha", "./internal/service"],
                                cwd=source, stdout=subprocess.PIPE, env=dict(env, BUNKER_TEST_MASTER=str(master), **settings))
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
        cfg = patcher._regional_banners(read(app / "patcher/config.json"))
        offers = content.japanese_campaigns()
        require(offers == (expected if region == "global" else {}), f"{region} offers")
        rows = content.catalogue(cfg)["summons"]
        require({r["id"]: r["destination"] for r in rows if r.get("japanese")} == offers, "picker mapping")
        require({r["destination"]: r["record"] for r in rows if "record" in r}
                == (linked if region == "global" else {}), "wrong regional Record pairings")
        require(all(r["name"].startswith("JP only · ") for r in rows if r.get("japanese")), "JP only labels")
        require(len(rows) == (538 if region == "global" else 497), "unexpected picker size")
        return cfg, [r["id"] for r in rows]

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

    def patch(name, selected):
        result = work / (name + ".bin.e")
        subprocess.run([sys.executable, "-B", str(app / "patcher/patch_masterdata.py"),
                        "--input", str(args.master), "--output", str(result), *content.arguments(selected, cfg)],
                       check=True, env=env, stdout=subprocess.DEVNULL)
        return result

    stock = dict(tables(patch("stock", content.everything())))
    opened = dict(tables(patch("all", choice(ids, all_events=True))))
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
        target = patch("exchanges-" + str(shops), chosen)
        snapshot = dict(tables(target))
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
    print("Verified picker mappings, calendar isolation, rates, draws, bonuses, Record and rerun exchanges.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--server", type=Path, required=True)
    parser.add_argument("--app", type=Path, required=True, help="prepared android/app/src/main/python or desktop pods/app")
    parser.add_argument("--master", type=Path, required=True, help="unpatched Global master")
    parser.add_argument("--jp", type=Path, help="unpatched Japanese master for the regional checks")
    parser.add_argument("--packages", type=Path, help="optional directory of Bunker Python dependencies")
    parser.add_argument("--go", default="go")
    with tempfile.TemporaryDirectory(prefix="summon-qa-") as temp:
        verify(parser.parse_args(), Path(temp).resolve())


if __name__ == "__main__":
    main()
