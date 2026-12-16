"""Validate field registration in isolation and, optionally, with a local release ZIP."""
import json
import os
from pathlib import Path
import sys
import unittest
from unittest.mock import patch
import zipfile

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "build/native_player"))
from compile_player import field_sync_libraries
from external_mods import parse
from external_mods.manifest import PLATFORMS
from mod_fixtures import field_spec


class Fields(unittest.TestCase):
    def test_windows_field_link_preserves_bundled_imports(self):
        bundled = b'WakeByAddressSingle\r\nWakeByAddressAll\r\nWaitOnAddress\r\n'
        for exports, expected in ((bundled, []), (b'__imp_WaitOnAddress\n', ['-lkernel32', '-lsynchronization'])):
            with self.subTest(exports=exports), patch('compile_player.subprocess.check_output', return_value=exports):
                self.assertEqual(field_sync_libraries(Path('bin/g++.exe'), Path('libreincomp_field.a')), expected)

    def test_settings_and_scene_correspondence(self):
        spec = field_spec()
        for platform in PLATFORMS:
            mod = parse(json.dumps(spec), platform)
            base = mod.resolve(mod.settings({}), platform)
            active = mod.resolve(mod.settings({"flag": True, "number": 15}), platform)
            self.assertEqual(base["patches"], active["patches"])
            mod.stage.bind(mod, active)
            self.assertEqual(active["stage"]["inputs"], [1, 15])
            scenes = [op["insert"] for op in active["patches"]
                      if op["table"] == "m_quest_scene" and op.get("insert")]
            self.assertEqual([r["QuestSceneType"] for r in scenes], [4, 3, 4])
            for row in scenes:
                original = row["QuestSceneType"]
                row["QuestSceneType"] = 7 - original
                with self.assertRaisesRegex(ValueError, "quest scene"):
                    mod.stage.bind(mod, active)
                row["QuestSceneType"] = original

    def test_invalid_descriptors(self):
        for change in [dict(scenes=[]), dict(settings=["missing"]), dict(settings=["flag"]*2),
                       dict(subtitle="<tag>"), dict(program="../x.wasm")]:
            with self.subTest(change=change), self.assertRaises(ValueError):
                spec = field_spec()
                spec["stage"].update(change)
                mod = parse(json.dumps(spec), "android")
                mod.files("android")

    @unittest.skipUnless(os.name == "nt" and os.environ.get("REINCOMP_TEST_MASTER") and
                         os.environ.get("REINCOMP_TEST_RECORD"), "requires a local Global master and field ZIP")
    def test_external_field_preserves_global_indexes(self):
        """Check an insert-only field with optional per-platform scene overrides."""
        from android_calendar import read_master
        from android_challenges import records
        from external_mods import tables

        with zipfile.ZipFile(os.environ["REINCOMP_TEST_RECORD"]) as pack:
            raw = pack.read("mod.json")
        toc, blob = read_master(os.environ["REINCOMP_TEST_MASTER"])
        for platform in PLATFORMS:
            mod = parse(raw, platform)
            active = mod.resolve(mod.settings({}), platform)
            mod.stage.bind(mod, active)
            changed = {}
            token = tables.candidate.set(tables.operations([active]))
            try:
                tables.apply(toc, blob, changed)
            finally:
                tables.candidate.reset(token)
            for table in {op["table"] for op in active["patches"]}:
                keys = tables._QUEST_INDEXES[table]

                def index(entries):
                    lookup = {tuple(row[k] for k in keys): row for row in entries}
                    self.assertEqual(len(lookup), len(entries), table)
                    self.assertEqual(list(lookup), sorted(lookup), table)
                    return lookup

                expected = index(records(toc, blob, {}, table))
                added = {}
                for op in active["patches"]:
                    if op["table"] != table:
                        continue
                    if op["insert"]:
                        row = op["insert"].copy()
                        key = tuple(row[k] for k in keys)
                        self.assertNotIn(key, expected)
                        self.assertNotIn(key, added)
                        added[key] = row
                    else:
                        self.assertEqual(table, "m_quest_scene")
                        added[tuple(op["match"][k] for k in keys)].update(op["set"])
                self.assertEqual(index(records(toc, blob, changed, table)), {**expected, **added}, table)


if __name__ == "__main__":
    unittest.main()
