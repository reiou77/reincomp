"""Portable campaigns, encounters and combat policies. No game data required."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import types
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "build/native_player"))
import external_mods as lib
from external_mods import effects, stories, workshop
from external_mods.manifest import PLATFORMS
from mod_fixtures import manifest as plain


def button(bind, action):
    return dict(type="button", rect=[80 * bind, 100, 60, 40], text=str(bind), bind=bind, action=action)


def campaign_input():
    """A collision rectangle, two actors and a single event journal for the native tests."""
    models = dict(player=[dict(shape="orb", color="#cccccc", pivot=[0, .5, 0])], unit=[dict(shape="box", color="#af6100")])
    level = dict(bounds=[-6, -5, 6, 5], spawn=[-2, 0], player="player", blockers=[[0, -1, 1, 1]],
                 actors=[dict(id="unit", model="unit", at=[-4, 0, 1], orders=[dict(move="follow", distance=1)])],
                 triggers=[dict(at=[-2, 0], label="Test", action="open")])
    options = {name: dict(label=name, type="toggle", default=name == "guide") for name in ("guide", "assist")}
    fight = dict(quest=928201, title="Test", force=1, background=1, waves=[["@unit"]],
                 firstClear=[dict(type="gems", count=10)], clear=dict(gold=25))
    actor = dict(id=9582001, costume=1000000, loadout=289, level=2650)
    return plain("matrix", options=options, menu=[dict(title="Level", scene="map", slot="subquests")],
                 encounters=dict(chapter=9582, quests=dict(test=fight), opponents=dict(unit=actor)),
                 scenes=dict(map=dict(text="", level=level, widgets=[button(1, "open")]),
                             panel=dict(text="", widgets=[button(1, "back")], choices=dict(wait="A")),
                             wait=dict(text="1", choices=dict(panel="B"))),
                 campaign=dict(models=models, inputs=["guide"], variables=dict(n=0),
                               actions=dict(open=dict(goto="panel"), back=dict(goto="map"),
                                            fight=dict(battle="test", goto="wait"), retry=dict(goto="wait"),
                                            close=dict(goto="map", add=dict(n=1), when=dict(n=0))),
                               events=[dict(on="choice", scene="panel", target="wait", action="fight"),
                                       dict(on="defeat", quest="test", action="retry"),
                                       dict(on="victory", quest="test", action="close")]),
                 battleAI=[dict(quest="test", actor="enemy", state=i, when="assist") for i in range(3)])


def direct_input():
    return plain("buttons", menu=[dict(title="Input", slot="menu", scene="start", direct=True)],
                 options=dict(amount=dict(type="slider", label="N", default=1)),
                 scenes=dict(start=dict(text="", layout="custom", widgets=[button(1, "count")],
                                        timers=[dict(afterMs=600, action="next")]),
                             end=dict(text="", widgets=[button(1, "back")])),
                 campaign=dict(inputs=["amount"], variables=dict(n=0), actions=dict(
                     count=dict(calc=dict(n="n + amount")), back=dict(goto="start", set=dict(n=0)),
                     next=dict(goto="end"))))


def technique_input():
    flags = ("counter", "relay")
    return plain("bindings", options={k: dict(label=k, type="toggle", default=True) for k in flags},
                 techniques=[dict(when=k, label=k, slot=i, cooldown=90, steps=[dict(input="next")])
                             for i, k in enumerate(flags, 1)])


SOURCE = json.dumps(campaign_input())


def resolve(raw=SOURCE, platform="windows", **settings):
    mod = lib.parse(raw, platform)
    assert not mod.resources(platform)
    return dict(mod.resolve(mod.settings(settings), platform), assets={})


def demo():
    return plain(menu=[dict(title="Card", scene="start", slot="menu")],
                 scenes=dict(start=dict(text="Count {n}", choices=dict(second="Try it")),
                             second=dict(text="End")),
                 campaign=dict(variables=dict(n=0), actions=dict(up=dict(add=dict(n=1))),
                               events=[dict(on="choice", scene="start", target="second", action="up")]))


class Portable(unittest.TestCase):
    def setUp(self):
        self.root = Path(self.enterContext(tempfile.TemporaryDirectory()))
        config = types.SimpleNamespace(GAME_DB_PATH=self.root / "game.db", DATA_DIR=self.root)
        self.enterContext(patch.dict(sys.modules, web=types.SimpleNamespace(config=config)))

    def test_campaign_on_all_players(self):
        expected = stories.encode([resolve()])
        self.assertEqual(expected[:4], b"RCS5")
        for platform in PLATFORMS:
            record = resolve(SOURCE, platform)
            self.assertEqual(expected, stories.encode([record]))
            self.assertEqual(record["campaign"]["inputs"], dict(guide=1))
            self.assertEqual(record["menu"][0]["slot"], "subquests")
            self.assertNotIn("battleAI", record)
            self.assertFalse(any(record.get(k) for k in ("native", "stage", "bundles")))
        self.assertNotEqual(expected, stories.encode([resolve(guide=False)]))

    def test_direct_entry(self):
        source = json.dumps(direct_input())
        expected = stories.encode([resolve(source)])
        self.assertEqual(expected[:4], b"RCS5")
        for platform in PLATFORMS:
            entry = resolve(source, platform)
            self.assertTrue(entry["menu"][0]["direct"])
            self.assertEqual(expected, stories.encode([entry]))
            self.assertNotEqual(expected, stories.encode([resolve(source, platform, amount=3)]))
            self.assertNotIn("native", entry)
        d = demo()
        d.pop("campaign")
        d["menu"][0].update(direct=True, slot="both")
        self.assertEqual(stories.encode([resolve(json.dumps(d))])[:4], b"RCS5")

    def test_old_formats_and_menu_slots(self):
        d = demo()
        d.pop("campaign")
        self.assertEqual(stories.encode([resolve(json.dumps(d))])[:4], b"RCS3")
        d["menu"][0].pop("slot")
        base = resolve(json.dumps(d))
        self.assertEqual(stories.encode([base])[:4], b"RCS2")
        self.assertEqual(stories.encode([base, resolve()])[:4], b"RCS5")
        self.assertFalse(stories.encode([]))

    def test_scoped_rules_and_repair(self):
        local = resolve(assist=True)
        self.assertNotIn("realTimeBattles", effects.plan([local])[1])
        data = dict(workshop.derived([local]))
        self.assertTrue(data[self.root / "external-tactics.conf"].startswith(b"RTA3 3\n928201 "))
        self.assertEqual(data[self.root / "external-quests.conf"], b"on\n")
        self.assertEqual(workshop.signed_in([local]), [(self.root / "external-current", None)])
        self.assertTrue(all(value is None for _, value in workshop.derived([])))
        self.assertIsNone(dict(workshop.derived([resolve()]))[self.root / "external-tactics.conf"])
        with self.assertRaisesRegex(ValueError, "928201"):
            effects.plan([local, dict(local, id="rival")])
        global_ai = resolve(json.dumps(plain(battleAI=[dict(actor="enemy", windup=31)])))
        self.assertTrue(effects.plan([local, global_ai])[1]["realTimeBattles"])
        self.assertTrue(dict(workshop.derived([global_ai]))[self.root / "external-tactics.conf"].startswith(b"RTA2 1"))
        with self.assertRaisesRegex(ValueError, "Real-time battles"):
            effects.plan([global_ai, dict(global_ai, id="another")])

    def test_transaction(self):
        files = workshop.derived([resolve(assist=True), resolve(json.dumps(technique_input()))])
        stories.publish(self.root, b"before", lambda: None, files)
        with self.assertRaises(OSError):
            stories.publish(self.root, b"after", lambda: (_ for _ in ()).throw(OSError()), workshop.derived([]))
        self.assertEqual((self.root / stories.INDEX).read_bytes(), b"before")
        for path, data in files:
            self.assertEqual(path.read_bytes(), data)
        stories.publish(self.root, b"", lambda: None, workshop.derived([]))
        self.assertEqual(list(self.root.iterdir()), [])

    def test_invalid_scripts(self):
        for change in [
                dict(when=dict(missing=1)), dict(when=dict(n=dict(min=9, max=8))),
                dict(add=dict(unknown=1)), dict(set=dict(n=1)), dict(goto="missing"),
                dict(finish=True, goto="start"), dict(when=dict(n=True)),
                dict(battle=dict(chapter=3, quest=9)), dict(extraCode="anything")]:
            with self.subTest(change=change), self.assertRaises(ValueError):
                spec = demo()
                spec["campaign"]["actions"]["up"].update(change)
                lib.parse(json.dumps(spec))
        for event in ("begin", "enter", "questStart", "victory", "retreat", "defeat"):
            with self.subTest(event=event), self.assertRaisesRegex(ValueError, "player choice"):
                spec = demo()
                spec["menu"][0]["slot"] = "subquests"
                spec["campaign"].update(actions=dict(up=dict(battle=dict(chapter=1, quest=2))),
                                        events=[dict(on=event, action="up")])
                lib.parse(json.dumps(spec))

    def test_input_and_timers(self):
        button = dict(type="button", rect=[82, 125, 190, 55], text="Open", bind=1, action="up")
        d = demo()
        start = d["scenes"]["start"] = dict(text="", layout="custom", widgets=[button])
        lib.parse(json.dumps(d))
        for w in [dict(bind=4), dict(rect=[500, 125, 190, 55]), dict(rect=[1110, 30, 99, 66], bind=2),
                  dict(rect=[350, 125, 190, 30], bind=2), dict(type="label"), dict(bind=10),
                  dict(bind=2, action="missing"), dict(rect=[1280, 720, 30, 36])]:
            with self.subTest(widget=w), self.assertRaises(ValueError):
                start["widgets"] = [button, dict(button, **w)]
                lib.parse(json.dumps(d))
        start["widgets"] = [button]
        for ms in [0, 90, 3600001]:
            start["timers"] = [dict(afterMs=ms, action="up")]
            with self.assertRaises(ValueError):
                lib.parse(json.dumps(d))

    def test_encounter_roster_and_payout(self):
        spec = json.loads(SOURCE)
        fight = spec["encounters"]["quests"]["test"]
        fight["firstClear"].extend([dict(type="item", id=1015, count=2), dict(type="costume", id=10100)])
        fight["clear"].update(userExp=30, characterExp=60, costumeExp=40)
        spec["encounters"]["opponents"]["unit"]["boss"] = True
        patches = resolve(json.dumps(spec))["patches"]

        def rows(table):
            return [p["insert"] for p in patches if p["table"] == "m_" + table]

        self.assertEqual(rows("battle_npc_deck")[0]["BattleNpcDeckCharacterUuid01"], "9582001")
        self.assertEqual(rows("battle_npc_deck_character_type")[0]["BattleEnemyType"], 2)
        self.assertEqual(rows("battle_npc_costume")[0]["Level"], 2650)
        self.assertEqual(rows("battle_npc_deck_character")[0]["MainBattleNpcWeaponUuid"], "289")
        self.assertEqual(rows("quest")[0]["QuestFirstClearRewardGroupId"], 928201)
        self.assertEqual([rows("quest")[0][k] for k in ("Gold", "UserExp", "CharacterExp", "CostumeExp")],
                         [25, 30, 60, 40])
        self.assertEqual([(r["SortOrder"], r["PossessionType"], r["PossessionId"], r["Count"])
                          for r in rows("quest_first_clear_reward_group")], [(1, 12, 0, 10), (2, 6, 1015, 2),
                                                                            (3, 1, 10100, 1)])
        for change in (dict(waves=[["@missing"]]), dict(waves=[[1]]), dict(clear=dict(gold=-1)),
                       dict(firstClear=[dict(type="weapon", id=9002025)]), dict(firstClear=[dict(type="item")]),
                       dict(firstClear=[dict(type="gems", id=42)]), dict(firstClear=[dict(type="paid")]),
                       dict(firstClear=[dict(type="gems")] * 2), dict(firstClear=[dict(type="gems", count=True)]),
                       dict(firstClear=[dict(type="weapon", id=101001, count=5)])):
            with self.subTest(change=change), self.assertRaises(ValueError):
                bad = json.loads(SOURCE)
                bad["encounters"]["quests"]["test"].update(change)
                lib.parse(json.dumps(bad))
        vanilla = json.loads(SOURCE)
        del vanilla["encounters"]["opponents"]
        fight = vanilla["encounters"]["quests"]["test"]
        fight.update(waves=[[1392, 1]], clear={}, firstClear=[])
        patches = resolve(json.dumps(vanilla))["patches"]
        self.assertFalse(rows("battle_npc_costume") or rows("quest_first_clear_reward_group"))
        self.assertEqual(rows("quest")[0]["QuestFirstClearRewardGroupId"], 0)
        self.assertEqual(rows("quest")[0]["Gold"], 0)

    def test_named_encounters(self):
        spec = json.loads(SOURCE)
        chapter = spec["encounters"]["quests"]
        chapter["outlet"] = dict(quest=928202, title="Outlet", force=3000, background=34004, waves=[[1], [1, 1392]])
        spec["campaign"]["actions"]["more"] = dict(battle="outlet")
        spec["campaign"]["events"].append(dict(on="victory", quest="outlet", action="close"))
        out = resolve(json.dumps(spec), assist=True)
        self.assertEqual(out["battleAI"][0]["quest"], 928201)
        spec["campaign"]["actions"] = dict(reversed(list(spec["campaign"]["actions"].items())))
        first = next(iter(resolve(json.dumps(spec))["campaign"]["actions"].values()))
        self.assertEqual(first["battle"]["quest"], 928201)
        self.assertEqual(out["campaign"]["events"][-1]["quest"], 928202)
        self.assertEqual(out["campaign"]["actions"]["more"]["battle"],
                         dict(quest=928202, title="Outlet", chapter=9582))
        self.assertTrue(all(p["insert"] and not p["clone"] for p in out["patches"]))
        waves = [p["insert"] for p in out["patches"] if p["table"] == "m_battle_group"]
        self.assertEqual([w["WaveNumber"] for w in waves], [1, 1, 2])
        self.assertEqual([w["WaveEndActAssetId"] for w in waves], [2, 3, 2])
        self.assertEqual(len({w["BattleId"] for w in waves}), 3)
        spec["menu"][0]["when"] = "guide"
        self.assertFalse(resolve(json.dumps(spec), guide=False)["patches"])
        for bad in [dict(quest=928201), dict(waves=[]), dict(waves=[[1, 2, 3, 4]]), dict(waves=[[1]]*4),
                    dict(quest=2147483647), dict(waves=[["../object"]])]:
            with self.subTest(bad=bad), self.assertRaises(ValueError):
                parsed = json.loads(json.dumps(spec))
                parsed["encounters"]["quests"]["outlet"].update(bad)
                lib.parse(json.dumps(parsed))
        spec["campaign"]["actions"]["more"]["battle"] = "missing"
        with self.assertRaisesRegex(ValueError, "Unknown encounter"):
            lib.parse(json.dumps(spec))

    def test_invalid_levels(self):
        for change in [dict(player="missing"), dict(spawn=[9000, 0]),
                       dict(blockers=[[-8, -1, 0, 2]]), dict(blockers=[[0, 1, 2, 1]]),
                       dict(cameras=[]), dict(speed=float("nan")), dict(sky="#90aabbee"),
                       dict(actors=[dict(model="unit", at=[0, 0, 0], orders=[dict(move="patrol")])]),
                       dict(triggers=[dict(at=[0, 0], action="fight")])]:
            with self.subTest(change=change), self.assertRaises(ValueError):
                spec = json.loads(SOURCE)
                spec["scenes"]["map"]["level"].update(change)
                lib.parse(json.dumps(spec))
        spec = json.loads(SOURCE)
        model = dict(shape="mesh", color="#aabbcc", vertices=[[0, 0, 0], [1, 0, 0], [0, 1, 0]],
                     faces=[[0, 1, 2]])
        spec["campaign"]["models"]["player"] = [model]
        lib.parse(json.dumps(spec))
        model["faces"] = [[0, 1, 3]]
        with self.assertRaisesRegex(ValueError, "triangle"):
            lib.parse(json.dumps(spec))
        model["faces"] = [[0, 1, 2]] * 12000
        spec["campaign"]["models"]["player"] = [model] * 5
        with self.assertRaises(ValueError):
            lib.parse(json.dumps(spec))

    def test_battle_buttons(self):
        source = json.dumps(technique_input())
        both = resolve(source)
        expected = dict(workshop.derived([both]))[self.root / "external-techniques.conf"]
        self.assertTrue(expected.startswith(b"RTM1 2\n0 1 90 "))
        for platform in PLATFORMS:
            self.assertEqual(expected, dict(workshop.derived([resolve(source, platform)]))
                             [self.root / "external-techniques.conf"])
        a, b = resolve(source, counter=False), resolve(source, relay=False)
        self.assertTrue(effects.plan([a, b])[1]["realTimeBattles"])
        with self.assertRaisesRegex(ValueError, "Real-time battles"):
            effects.plan([a, dict(id="stock", effects=dict(realTimeBattles=False))])
        with self.assertRaisesRegex(ValueError, "both control"):
            effects.plan([a, both])
        none = resolve(source, counter=False, relay=False)
        self.assertIsNone(dict(workshop.derived([none]))[self.root / "external-techniques.conf"])
        self.assertNotIn("realTimeBattles", effects.plan([none])[1])
        for bad in [dict(slot=5), dict(label="<b>"), dict(steps=[]), dict(steps=[dict(input="fly")]),
                    dict(steps=[dict(at=1, input="next")]), dict(steps=[dict(input="attack")] * 2),
                    dict(steps=[dict(input="previous"), dict(at=90, input="target")])]:
            spec = json.loads(source)
            spec["techniques"][0].update(bad)
            with self.subTest(change=bad), self.assertRaises(ValueError):
                lib.parse(json.dumps(spec))

    def test_stateful_tactics(self):
        source = json.dumps(plain(battleAI=[
            dict(actor="enemy", state=0, nextState=1, hpAtLeast=60, until=100, recovery=66),
            dict(actor="enemy", state=1, nextState=0, hpAtLeast=60, until=100, recovery=81),
            dict(actor="player", action="evade", dodgeLead=0)]))
        for platform in PLATFORMS:
            file = self.root / "external-tactics.conf"
            other = resolve(json.dumps(plain(battleAI=[dict(actor="enemy"), dict(actor="ally")])))
            lines = dict(workshop.derived([resolve(source, platform), other]))[file].splitlines()
            self.assertEqual(lines[0], b"RTA3 5")
            self.assertTrue(lines[1].endswith(b" 60 0 1 100 5"))
            self.assertTrue(lines[2].endswith(b" 60 1 0 100 5"))
            self.assertTrue(lines[3].endswith(b" 1 -1 -1 0 0"))
            self.assertTrue(lines[-1].endswith(b" 1 -1 -1 0 5"))

    def test_invalid_tactics(self):
        for values in [dict(actor="player", priority=9), dict(actor="ally", target="first"),
                       dict(actor="enemy", action="evade"), dict(actor="ally", windup=60),
                       dict(actor="player", when="missing"), dict(actor="enemy", quest=-1),
                       dict(actor="player", every=0), dict(actor="player", recovery=1),
                       dict(actor="enemy", hpAtLeast=50, hpAtMost=49), dict(actor="enemy", state=256),
                       dict(actor="ally", nextState=-1), dict(actor="player", action="attack", dodgeLead=3),
                       dict(actor="enemy", after=20, until=20), dict(actor="player", action="evade", dodgeLead=21),
                       dict(actor="player", target="anything")]:
            with self.subTest(rule=values), self.assertRaises(ValueError):
                lib.parse(json.dumps(plain(battleAI=[values])))


    def test_formulas(self):
        game = scripted()
        expected = stories.encode([resolve(json.dumps(game))])
        self.assertTrue(expected.startswith(b"RCS4"))
        for platform in PLATFORMS:
            self.assertEqual(expected, stories.encode([resolve(json.dumps(game), platform)]))
        self.assertEqual(resolve(json.dumps(game), mode="high")["campaign"]["inputs"]["mode"], 1)
        for expr in ["", "x", "1e5", "1 1", "+", "1000001", "min(1,)", "n()", "n ** 2",
                     "abs(n, n)", "a[1]", "n = 2", "1 +", "max(mode)", ".__class__", "{n",
                     "(" * 17 + "1" + ")" * 17, "1+" * 52 + "n", "3/2)"]:
            game = scripted()
            game["campaign"]["actions"]["mix"]["guard"] = expr
            with self.subTest(formula=expr), self.assertRaises(ValueError):
                lib.parse(json.dumps(game))
        for args in [dict(run=["mix"]), dict(run=["absent"]), dict(run=["double"] * 17),
                     dict(calc={"mode": "1"}), dict(set={"a": 1})]:
            game = scripted()
            game["campaign"]["actions"]["mix"].update(args)
            with self.subTest(args=args), self.assertRaises(ValueError):
                lib.parse(json.dumps(game))


def scripted():
    game = demo()
    game["options"] = dict(mode=dict(type="select", label="Mode", choices=dict(low="Low", high="High"),
                                     default="low"))
    campaign = game["campaign"]
    campaign.update(inputs=["mode"])
    campaign["variables"].update(a=1, b=3, c=0, d=0, e=0, f=0, g=0, h=0)
    campaign["actions"].update(
        mix=dict(guard="a < b && mode == 0", run=["double", "skip"],
                 calc=dict(a="b", b="a", c="pick(!mode, (a + b * 3) / 2, 18)",
                           d="max(-5, -7 % 3) + abs(-2) - 1", e="1000000 * 1000000",
                           f="clamp(-5, -2, 8)", g="4 / 0 + n % 0",
                           h="min({a}, b) <= a && b > 2 && b != 4 && (a >= 3 || mode == 0)")),
        double=dict(guard="a == 3", calc=dict(c="c * 2")),
        skip=dict(guard="a == 1", set=dict(b=8)))
    return game


def fixture():
    game = scripted()
    game["campaign"]["models"] = dict(marker=[
        dict(id="axle", shape="box", color="#223344", pivot=[0, 1, 0], cycle="distance", frames=[
            dict(phase=0), dict(phase=.5, at=[1, 0, 0], rotate=[0, 0, 90])]),
        dict(parent="axle", at=[0, 2, 0], shape="mesh", color="#ffffff", texture="marker.png",
             vertices=[[0, 0, 0], [1, 0, 0], [0, 1, 0]], uv=[[0, 0], [1, 0], [0, 1]], faces=[[0, 1, 2]])])
    mod = lib.parse(json.dumps(game), "windows")
    first = mod.resolve(mod.settings({}), "windows")
    first["assets"] = {"marker.png": "c" * 64 + ".png"}
    controls = json.dumps(direct_input())
    return stories.encode([first, resolve(), resolve(controls),
                           dict(resolve(controls, amount=3), id="buttons-second")])


def native(compiler):
    with tempfile.TemporaryDirectory() as tmp:
        out = Path(tmp)
        binary = out / "game.bin"
        binary.write_bytes(fixture())
        flags = ["-static"] if sys.platform == "win32" else []
        suffix = ".exe" if sys.platform == "win32" else ""
        tests = Path(__file__).parent
        for test in ("external-follow", "inertia-camera", "free-cam-controls"):
            target = out / (test + suffix)
            if test == "free-cam-controls":
                args = ["-std=c++17", tests / (test + ".cpp")]
            else:
                args = ["-x", "c", "-std=c11", "-I" + str(tests / "camera"), tests / (test + ".c"), "-lm"]
            subprocess.run([compiler, "-O2", *flags, *args, "-o", target], check=True)
            subprocess.run([target], check=True)
        for test in ("mod-tactics", "mod-workshop"):
            target = out / (test + suffix)
            source = Path(__file__).with_name(test + ".cpp")
            subprocess.run([compiler, "-std=c++17", "-O2", "-I" + str(ROOT / "host"),
                            *flags, source, "-o", target], check=True)
            subprocess.run([target, *([binary] if test == "mod-workshop" else []), out / (test + "-data")], check=True)


if __name__ == "__main__":
    if len(sys.argv) == 3 and sys.argv[1] == "--fixture":
        Path(sys.argv[2]).write_bytes(fixture())
    elif len(sys.argv) == 3 and sys.argv[1] == "--compiler":
        native(sys.argv[2])
    else:
        unittest.main()
