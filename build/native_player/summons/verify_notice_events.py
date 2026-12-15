"""Check the original event tables in the English notices against pinned JP masters."""

import argparse
import hashlib
import json
from pathlib import Path
import sys

HERE = Path(__file__).resolve().parent


def check_event(event, table):
    """Resolve the quest bonuses independently of the summon roster and featured set."""
    def require(ok, field):
        if not ok:
            raise ValueError(f"{event['event']}: unexpected {field}")

    def one(key, field, value):
        rows = [x for x in table(key) if x[field] == value]
        require(len(rows) == 1, f"{key} for {field}={value}")
        return rows[0]

    chapter = one("event_quest_chapter", "EventQuestChapterId", event["chapter"])
    sequences = {r["EventQuestSequenceId"] for r in table("event_quest_sequence_group")
                 if r["EventQuestSequenceGroupId"] == chapter["EventQuestSequenceGroupId"]}
    quests = {r["QuestId"] for r in table("event_quest_sequence") if r["EventQuestSequenceId"] in sequences}
    bonuses = {r["QuestBonusId"] for r in table("quest") if r["QuestId"] in quests} - {0}
    rows = [r for r in table("quest_bonus") if r["QuestBonusId"] in bonuses]
    require(bonuses and len(rows) == len(bonuses), "quest bonus links")

    def members(kind):
        key = f"QuestBonus{kind.title()}GroupId"
        groups = {r[key] for r in rows}
        require(len(groups) == 1, f"{kind} group across difficulties")
        return [r for r in table(f"quest_bonus_{kind}_group") if r[key] and r[key] in groups]

    for kind, ids in (("costume", event["costumes"]),
                      ("character", [event["character"]] if "character" in event else [])):
        group = members(kind)
        require(sorted(r[kind.title() + "Id"] for r in group) == sorted(ids), f"resonant {kind} list")
        require(all(r["QuestBonusEffectGroupId"] == 1001 for r in group), f"{kind} effect")

    # The renderer uses the English description of this exact level and detail.
    effect = one("quest_bonus_effect_group", "QuestBonusEffectGroupId", 1001)
    ability = one("quest_bonus_ability", "QuestBonusEffectId", effect["QuestBonusEffectId"])
    require((effect["QuestBonusType"], ability["AbilityId"], ability["Level"]) == (1, 10000005, 1), "ability")
    linked = one("ability", "AbilityId", ability["AbilityId"])
    level = one("ability_level_group", "AbilityLevelGroupId", linked["AbilityLevelGroupId"])
    detail = one("ability_detail", "AbilityDetailId", level["AbilityDetailId"])
    require(level["LevelLowerLimit"] <= ability["Level"] and detail["DescriptionAbilityTextId"] == 10000023,
            "attack effect description")

    # Each evolution has the same five ascension thresholds. Only the base
    # weapon appears in the article. Check every row, including evolved forms.
    base = {r["WeaponEvolutionGroupId"]: r["WeaponId"] for r in table("weapon_evolution_group")
            if r["EvolutionOrder"] == 1}
    weapons = {r["WeaponId"]: base[r["WeaponEvolutionGroupId"]] for r in table("weapon_evolution_group")}
    effects = {r["QuestBonusEffectGroupId"]: r["QuestBonusEffectId"]
               for r in table("quest_bonus_effect_group") if r["QuestBonusType"] == 3}
    drops = {r["QuestBonusEffectId"]: r for r in table("quest_bonus_drop_reward")}
    actual = {}
    for row in members("weapon"):
        drop = drops[effects[row["QuestBonusEffectGroupId"]]]
        require((drop["PossessionType"], drop["PossessionId"]) == (6, event["currency"]), "quest currency")
        actual.setdefault(row["WeaponId"], []).append((row["LimitBreakCountLowerLimit"], drop["AdditionalCount"]))
    require({str(weapons[wid]) for wid in actual} == set(event["weapons"]), "resonant weapon list")
    for wid, amounts in actual.items():
        expected = event["weapons"][str(weapons[wid])]
        require(len(expected) == 5 and sorted(amounts) == list(enumerate(expected)), f"bonus counts for {wid}")

    if "character" in event:
        exchange = event["exchange"]
        item = one("shop_item", "ShopItemId", exchange["shopItem"])
        require((item["PriceType"], item["PriceId"], item["Price"]) == (1, event["currency"], 200), "exchange cost")
        contents = sorted((r["PossessionType"], r["PossessionId"], r["Count"])
                          for r in table("shop_item_content_possession") if r["ShopItemId"] == exchange["shopItem"])
        require(contents == [(1, exchange["costume"], 1), (2, exchange["weapon"], 1)], "exchange contents")
        costume = one("costume", "CostumeId", exchange["costume"])
        require(costume["CharacterId"] == event["character"], "character shown beside the bonus")


def verify(folder):
    from android_calendar import read_master
    from tools import dump_masterdata as dump

    schemas = dump.load_schemas()
    events = json.loads((HERE / "notice_events.json").read_bytes())
    for asset, event in events.items():
        path = folder / event["snapshot"]
        if hashlib.sha256(path.read_bytes()).hexdigest() != event["sha256"]:
            raise ValueError(f"unexpected master for {asset}: {path.name}")
        toc, blob = read_master(path)

        def table(key):
            name = "m_" + key
            rows = dump.decompress_table(blob, *toc[name])
            return dump.rows_to_dicts(rows, schemas[name][1])

        check_event(event, table)
        print(f"{asset} verified against {path.name} ({event['event']})")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--snapshots", required=True, type=Path, help="directory of original Japanese .bin.e files")
    parser.add_argument("--app", required=True, type=Path, help="prepared Bunker Python app")
    parser.add_argument("--packages", type=Path, help="optional directory of Bunker Python dependencies")
    args = parser.parse_args()
    if args.packages:
        sys.path.insert(0, str(args.packages.resolve()))
    sys.path.insert(0, str(args.app.resolve()))
    verify(args.snapshots)
