"""Cross-platform gameplay manifest, reversible controls and validation."""
import io
import json
from pathlib import Path
import sys
import tempfile
import types
import unittest
from unittest.mock import patch
import zipfile

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT/"build/native_player"))
sys.path.insert(0, str(ROOT/"build"))
import mod_examples
import external_mods as lib
from external_mods import effects, tables
from external_mods.manifest import PLATFORMS
from external_mods.pages import Selection
from mod_fixtures import grant as grant_policy, manifest


def follow():
    return manifest("camera", options={
        key: dict(type="slider", label=key, min=lo, max=hi, default=v)
        for key, lo, hi, v in [("distance", 300, 600, 380), ("pitch", -5, 5, 0)]},
        camera=dict(distance=dict(option="distance"), pitch=dict(option="pitch")))


def scale_rule():
    return manifest("scale", effects=dict(weaknessOnly=False), rules=[dict(event="challenge", multiplier=2)],
                    patches=[dict(table="m_attribute_damage_coefficient",
                                  match=dict(AttributeDamageCoefficientGroupId=1,
                                             DamageCoefficientPermil=dict(max=1000)),
                                  scale=dict(DamageCoefficientPermil=dict(by=1, divide=2)))])


class Gameplay(unittest.TestCase):
    def setUp(self):
        self.save = Path(self.enterContext(tempfile.TemporaryDirectory()))
        self.tools = self.save/"pods"
        self.tools.mkdir()
        config = types.SimpleNamespace(DATA_DIR=self.tools, GAME_DB_PATH=self.save/"game.db")
        self.runtime = types.SimpleNamespace(write_json=lambda path, data: path.write_text(json.dumps(data)))
        self.enterContext(patch.dict(sys.modules, web=types.SimpleNamespace(config=config),
                                     android_runtime=self.runtime))
        self.game = self.save/effects.SERVER_FILE
        self.player = self.save/effects.PLAYER_FILE

    def install(self, spec, platform="windows"):
        archive = io.BytesIO()
        with zipfile.ZipFile(archive, "w") as z:
            z.writestr("mod.json", json.dumps(spec))
        lib.install_pack(self.tools, archive, platform)
        p, digest, _ = lib.scan(self.tools, platform)[0][spec['id']]
        return Selection(id=p.id, enabled=True, digest=digest, values=p.settings({}))

    def test_coverage(self):
        spec = {key: True for key in (*effects.SWITCHES, *effects.PLAYER)}
        spec.update(rewardMultiplier=4, expMultiplier=2, hardEnemies=1.5,
                    storyCharacter=24003, storyCharacters={"10113": 0, "-4001001": 10112})
        self.assertEqual(len(spec), 27)
        self.assertEqual(set(spec), effects.LABELS.keys())
        for platform in PLATFORMS:
            mod = lib.parse(json.dumps(manifest(effects=spec)), platform)
            doc, player = effects.plan([mod.resolve({}, platform)])
            self.assertEqual(len(doc["settings"]), 17)
            self.assertEqual(player, dict.fromkeys(effects.PLAYER, True))
            self.assertEqual(doc["settings"]["storyCharacters"]["-4001001"], 10112)
            self.assertNotIn("10113", doc["settings"]["storyCharacters"])
            self.assertEqual(len(doc["settings"]["storyCharacters"]), 6)

    def test_explicit_choice_mapping(self):
        choice = dict(type="select", label="Strength", default="easy", choices={"easy": "Normal", "hard": "Hard"})
        mod = lib.parse(json.dumps(manifest(options={"difficulty": choice}, effects={
            "hardEnemies": {"option": "difficulty", "choices": {"easy": 1, "hard": 1.5}}})))
        self.assertEqual(mod.resolve({"difficulty": "hard"})["effects"]["hardEnemies"], 1.5)

    def test_all_individual_examples(self):
        ids = set()
        self.assertEqual(mod_examples.HELP.keys(), effects.LABELS.keys())
        for key in effects.LABELS:
            spec = mod_examples.example(key)
            self.assertNotIn(spec["id"], ids)
            ids.add(spec["id"])
            for platform in PLATFORMS:
                with self.subTest(key=key, platform=platform):
                    mod = lib.parse(json.dumps(spec), platform)
                    self.assertEqual(set(mod.effects), {key})
                    self.assertTrue(mod.options)
                    self.assertIn(key, mod.resolve(mod.settings({}), platform)["effects"])
        self.assertEqual(len(ids), 27)

    def test_costume_picker_and_exclusive_cast(self):
        entry = self.install(mod_examples.example("storyCharacters"))
        names = dict(roles={"10105": "First role"}, groups=[])
        with patch.object(effects, "costume_choices", return_value=names):
            row, = lib.catalog(self.tools)["mods"]
        self.assertEqual(len(row["options"]), 25)
        self.assertEqual(row["options"]["role-10105"]["label"], "First role")
        self.assertEqual(row["options"]["role-10112"]["label"], "Role 10112")
        self.assertTrue(row["changesData"])
        mod = lib.parse(json.dumps(mod_examples.example("storyCharacters")))
        option = mod.options["role-10105"]
        for invalid in (True, "10111", -2, 2147483648):
            with self.assertRaises(ValueError):
                option.check(invalid)
        picks = {**entry.values, "role-10105": 10111, "role-10113": -4001001}
        self.assertEqual(mod.resolve(mod.settings({}, picks))["effects"]["storyCharacters"],
                         {"10105": 10111, "10113": -4001001})
        all_roles = self.install(mod_examples.example("storyCharacter"))
        with self.assertRaisesRegex(ValueError, "both control"):
            lib.activate(self.tools, [entry, all_roles])
        self.assertFalse(self.game.exists())

    def test_invalid_documents_rejected_before_install(self):
        for spec in [
            dict(effects={"path": True}), dict(effects={"realTimeBattles": 1}),
            dict(effects={"noDeath": "true"}), dict(effects={"hardEnemies": 4}),
            dict(effects={"hardEnemies": float("nan")}), dict(effects={"storyCharacter": -8}),
            dict(effects={"storyCharacters": {"9999": 10101}}), dict(effects={"storyCharacters": {"10113": True}}),
            dict(effects={"staminaFree": {"option": "missing"}}), dict(effects={"expMultiplier": 11}),
            dict(options={"pick": dict(type="costume", label="Pick", default=2)},
                 effects={"expMultiplier":{"option":"pick"}}),
            dict(camera={"distance": 0}), dict(camera={"wat": True}),
            dict(camera={"pitch": 1}, effects={"freeCamera": True}),
            dict(options={"pick": dict(type="select", label="X", default="on", choices={"on":"On", "off":"Off"})},
                 effects={"freeCamera":{"option":"pick", "choices":{"on":True, "off":2}}}),
            dict(rules=[dict(event="challenge", multiplier=11)]),
            dict(rules=[dict(event="grant", item=0, to="gold", amount=5)]),
            dict(rules=[dict(event="grant", item=1002, to="paid", amount=5)]),
            dict(rules=[dict(event="grant", item=1002, to="gold", amount=5, when="missing")]),
            dict(patches=[dict(table="m_test", match=dict(A={"min":3, "max":2}), scale=dict(B={"by":1}))]),
            dict(patches=[dict(table="m_test", match=dict(A=1), scale=dict(B={"by":2,"divide":0}))]),
            dict(patches=[dict(table="m_test", match=dict(A=1), scale=dict(B={"by":2}), set={"B":3})]),
        ]:
            with self.subTest(spec=spec), self.assertRaises(ValueError):
                self.install(manifest(**spec))
        self.assertEqual(lib.scan(self.tools), ({}, []))
        self.assertFalse(self.game.exists() or self.player.exists())

    def test_numerical_edit_and_range(self):
        mod = lib.parse(json.dumps(scale_rule()))
        op, = mod.resolve(mod.settings({}))["patches"]
        columns = [(0, "int", "AttributeDamageCoefficientGroupId"), (1, "int", "DamageCoefficientPermil")]
        rows = [[1, 1000], [1, 999], [1, 1200], [2, 1000]]
        tables._edit(rows, columns, op)
        self.assertEqual(rows, [[1, 500], [1, 499], [1, 1200], [2, 1000]])
        op["scale"]["DamageCoefficientPermil"].update(by=2147483647, divide=1)
        with self.assertRaisesRegex(ValueError, "range"):
            tables._edit(rows, columns, op)
        with self.assertRaisesRegex(ValueError, "integer"):
            tables._edit([[1, "abc"]], [(0,"int",columns[0][2]),(1,"string",columns[1][2])], op)

    def test_inertial_camera(self):
        spec = manifest("inertia", options=dict(
            response=dict(type="slider", label="Value", min=25, max=200, default=100),
            run=dict(type="slider", label="Run", default=480, min=400, max=600)),
            camera=dict(distance=380, height=170, pitch=4, runDistance=dict(option="run"),
                        sprintDistance=500, inertia=True, sensitivity=dict(option="response")))
        for platform in PLATFORMS:
            entry = lib.parse(json.dumps(spec), platform)
            config = entry.resolve(entry.settings({}), platform)["camera"]
            self.assertEqual((config["distance"], config["height"], config["pitch"]), (380, 170, 4))
            self.assertEqual((config["runDistance"], config["sprintDistance"]), (480, 500))
            self.assertTrue(config["inertia"])
        for invalid in ({"inertia": 1}, {"sensitivity": 100}, {"inertia": True, "sensitivity": 201},
                        {"inertia": True, "runSpeed": 900, "sprintSpeed": 300}):
            with self.assertRaises(ValueError):
                lib.parse(json.dumps(manifest(camera=invalid)), "android")
        pursuit, trail = self.install(spec), self.install(follow())
        pursuit.values.update(response=75, run=550)
        lib.activate(self.tools, [pursuit])
        settings = self.player.read_text()
        for key in ("inertia=1", "runDistance=550", "sensitivity=75"):
            self.assertIn("follow." + key + "\n", settings)
        with self.assertRaisesRegex(ValueError, "both control"):
            lib.activate(self.tools, [trail, pursuit])
        self.assertEqual(self.player.read_text(), settings)
        lib.activate(self.tools, [trail])
        self.assertNotIn("follow.inertia", self.player.read_text())
        lib.activate(self.tools, [])
        self.assertFalse(self.player.exists())

    def test_controls_and_removal_do_not_edit_preferences(self):
        originals = {"mods.json": '{"storyFriends":true}', "free_cam.conf": "enabled=off\n",
                     "battle_mods.conf": "one_hit=on\n"}
        for path, content in originals.items():
            (self.save/path).write_text(content)
        cam = self.install(follow())
        grant = self.install(grant_policy())
        grant.values["amount"] = 450
        cam.values.update(pitch=-3, distance=500)
        self.assertFalse(lib.activate(self.tools, [cam, grant]))
        self.assertEqual(json.loads(self.game.read_bytes())["grants"][0]["amount"], 450)
        self.assertIn("follow.distance=500\n", self.player.read_text())
        self.assertIn("follow.pitch=-3\n", self.player.read_text())
        self.assertTrue(effects.effective({"storyFriends": True})["storyFriends"])
        grant.values.update(convert=False, skip=False)
        lib.activate(self.tools, [grant])
        self.assertFalse(self.player.exists())
        self.assertFalse(effects.effective({})["externalGrants"])
        self.assertFalse(effects.effective({"freeSkips": True})["freeSkips"])
        lib.activate(self.tools, [])
        self.assertFalse(self.game.exists())
        self.assertEqual({path: (self.save/path).read_text() for path in originals}, originals)

    def test_conflicts_and_rollback(self):
        camera = self.install(follow())
        other = self.install(manifest("other", effects={"freeCamera": True}))
        grant = self.install(grant_policy())
        duplicate = self.install(manifest("duplicate", rules=[dict(event="grant", item=1002, to="gold", amount=5)]))
        lib.activate(self.tools, [camera])
        before = (self.player.read_bytes(), lib.state(self.tools))
        for pair in ([camera, other], [grant, duplicate]):
            with self.assertRaisesRegex(ValueError, "both control"):
                lib.activate(self.tools, pair)
        with patch.object(self.runtime, "write_json", side_effect=OSError("full")):
            with self.assertRaisesRegex(OSError, "full"):
                lib.activate(self.tools, [grant])
        self.assertEqual((self.player.read_bytes(), lib.state(self.tools)), before)
        self.assertFalse(self.game.exists())

    def test_apply_reconciles_missing_and_stale_overrides(self):
        entries = [self.install(follow()), self.install(grant_policy())]
        lib.activate(self.tools, entries)
        expected = self.game.read_bytes(), self.player.read_bytes()
        self.game.unlink()
        self.player.write_bytes(b"freeCamera=0\n")
        self.assertTrue(lib.catalog(self.tools)["restore"])
        self.assertFalse(lib.activate(self.tools, entries))
        self.assertFalse(lib.catalog(self.tools)["restore"])
        self.assertEqual((self.game.read_bytes(), self.player.read_bytes()), expected)
        lib.activate(self.tools, [])
        self.game.write_bytes(expected[0])
        lib.activate(self.tools, [])
        self.assertFalse(self.game.exists())

    def test_server_size_limit_checked_before_publish(self):
        policy, player = effects.plan([])
        policy["grants"] = [dict(item=1, to="gems", amount=1)] * 30000
        with self.assertRaisesRegex(ValueError, "1 MiB"):
            effects.files((policy, player))
        self.assertFalse(self.game.exists())

    def test_missing_clean_calendar_copy_refuses_double_scaling(self):
        path = self.save/"calendar"
        path.write_bytes(b"altered by an earlier selection")
        challenges = types.SimpleNamespace(_loaded_files=lambda: [path], _copies=dict,
                                           _state=lambda: {"copies": {"current": "missing-file"}})
        with patch.dict(sys.modules, android_challenges=challenges,
                        android_patcher=types.SimpleNamespace(folder=lambda:self.save)), \
                patch.object(self.runtime, "fingerprint", return_value="current", create=True):
            with self.assertRaisesRegex(ValueError, "clean master copy"):
                tables.rebuild([], lambda: self.fail("published without a clean copy"))

    def test_pending_challenge_is_visible_only_inside_rebuild(self):
        mod = self.install(scale_rule())
        def fail(patches, publish):
            self.assertFalse(effects.effective({"weaknessOnly": True})["weaknessOnly"])
            self.assertEqual(effects.effective({})["externalBonus"], 2)
            raise ValueError("failed master")
        with patch.object(tables, "rebuild", fail), self.assertRaisesRegex(ValueError, "failed master"):
            lib.activate(self.tools, [mod])
        self.assertIsNone(effects.candidate.get())
        self.assertFalse(self.game.exists())
        self.assertEqual(effects.effective({})["externalBonus"], 1)


if __name__ == "__main__":
    unittest.main()
