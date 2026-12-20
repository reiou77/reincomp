"""Desktop pack format, UI routes, permissions and reversible table edits."""
import io
import json
from pathlib import Path
import sys
import tempfile
import types
import unittest
from unittest.mock import patch
import zipfile

from fastapi import FastAPI
from fastapi.testclient import TestClient

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import external_mods as mods
from external_mods import pages, tables

BASE = "/external-mods"


class Library(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.tools = Path(temp.name)/"pods"
        self.tools.mkdir()
        runtime = types.SimpleNamespace(LIVE_SAFE=frozenset(),
                                        write_json=lambda path, value: path.write_text(json.dumps(value)))
        config = types.SimpleNamespace(GAME_DB_PATH=self.tools.parent / "game.db", DATA_DIR=self.tools)
        overrides = patch.dict(sys.modules, android_runtime=runtime, web=types.SimpleNamespace(config=config))
        overrides.start()
        self.addCleanup(overrides.stop)
        app = FastAPI()
        # Stand in for the Bunker checkout used when staging a desktop build.
        (self.tools/"base.html").write_text(
            '<main data-page="{{ active }}">{% block content %}{% endblock %}</main>')
        with patch.object(pages, "SHARED_TEMPLATES", self.tools):
            pages.install(app, self.tools)
        self.assertNotIn(BASE+"/apply", runtime.LIVE_SAFE)
        self.client = TestClient(app, headers={"origin": "http://testserver"})

    def pack(self, key="example", files=None, **changes):
        manifest = dict(api=1, id=key, version="1", name="Example", author="Tester",
                        menu=[{"scene": "intro", "title": "Open"}], scenes={"intro": {"text": "Hello"}})
        manifest.update(changes)
        stream = io.BytesIO()
        with zipfile.ZipFile(stream,"w") as archive:
            archive.writestr("pack/mod.json", json.dumps(manifest))
            archive.writestr("../should-not-extract", "ignored")
            for name, data in (files or {}).items():
                archive.writestr("pack/"+name, data)
        result = self.client.post(BASE+"/import", files={"file": ("pack.zip", stream.getvalue())})
        self.assertFalse((self.tools.parent/"should-not-extract").exists())
        return result

    def rows(self):
        result = self.client.get(BASE+"/library").json()
        return [dict(id=m["id"], digest=m["digest"], values=m["values"], enabled=True) for m in result["mods"]]

    def test_field_options_and_index_are_game_only(self):
        walk = dict(deck="room.field", actor="guide.field", spawn=200, width=1280, guide="guide",
                    stops=[dict(x=300, label="Door", scene="note")])
        pack = dict(key="walk", name="Walk", menu=[dict(title="Walk", scene="hall")],
                    options={"guide": dict(type="toggle", label="Guide", default=True),
                             "recipient": dict(type="text", label="Name", default="Reader")},
                    scenes={"hall": dict(text="Hall", walk=walk), "note": dict(text="From {recipient}")})
        files = {"room.field": b"fixture", "guide.field": b"fixture"}
        self.assertEqual(self.pack(files=files, **pack).status_code, 200)
        self.assertEqual(self.pack(files=files, **pack).status_code, 400)
        self.pack(options={"guide": {"type": "toggle", "label": "Guide", "default": True}})
        other, story = self.rows()
        index = self.tools/"external-scenes.bin"
        self.assertFalse(index.exists())
        story["values"].update(guide=False, recipient="Aster")
        self.assertEqual(self.client.post(BASE+"/apply", json=[story, other]).status_code, 200)
        self.assertTrue(index.read_bytes().startswith(b"RCS2"))
        self.assertIn(b"From Aster", index.read_bytes())
        self.assertNotIn(b"{recipient}", index.read_bytes())
        self.assertIn(b"Door", index.read_bytes())
        self.assertIn(b".field", index.read_bytes())
        self.assertFalse(mods.state(self.tools)["active"][0]["scenes"]["hall"]["walk"]["guide"])
        self.assertTrue(self.rows()[1]["values"]["guide"])
        self.assertEqual(self.client.get(BASE+"/play/walk/hall").status_code, 404)
        self.assertIn('<main data-page="external-mods">', self.client.get(BASE).text)
        story["enabled"] = False
        self.assertEqual(self.client.post(BASE+"/apply", json=[story]).status_code, 200)
        self.assertFalse(index.exists())
        self.assertEqual(self.rows()[0]["values"],story["values"])
        for key, invalid in [("guide",1), ("recipient","a\nb")]:
            bad = dict(story, values={**story["values"], key: invalid})
            self.assertEqual(self.client.post(BASE+"/apply", json=[bad]).status_code, 400)
        self.assertEqual(self.rows()[0]["values"], story["values"])

    def test_invalid_field_references(self):
        walk = dict(deck="room.field", actor="actor.field", spawn=200, width=1280,
                    stops=[dict(x=200, label="Enter", scene="intro")])
        for changes in (dict(spawn=-1), dict(stops=[]), dict(actor="actor.png"),
                        dict(guide="unlisted"), dict(stops=[dict(x=100,label="OK",scene="absent")])):
            with self.subTest(changes=changes):
                self.assertEqual(self.pack(scenes={"intro":dict(text="Test", walk={**walk,**changes})},
                    files={"room.field":b"data","actor.field":b"data","actor.png":b"data"}).status_code,400)

    def test_requirements_conflicts_and_duplicate_id(self):
        self.pack("expansion", requires=["base"])
        self.pack("base")
        self.pack("rival", conflicts=["base"])
        base, expansion, rival = self.rows()
        for bad in [[expansion], [expansion, base], [base, rival], [base,base]]:
            self.assertEqual(self.client.post(BASE+"/apply", json=bad).status_code, 400)
        self.assertEqual(self.client.post(BASE+"/apply", json=[base,expansion]).status_code, 200)
        self.assertEqual([m["id"] for m in mods.state(self.tools)["active"]], ["base","expansion"])
        duplicate = mods.library(self.tools)/"duplicate"
        duplicate.mkdir()
        (duplicate/"mod.json").write_bytes((duplicate.parent/"base/mod.json").read_bytes())
        self.assertNotIn("base", mods.scan(self.tools)[0])
        self.assertTrue(mods.catalog(self.tools)["errors"])

    def test_untrusted_bytes_cannot_silently_replace_active_code(self):
        name = "test.dll" if mods.PLATFORM == "windows" else "test.so"
        self.pack(native={mods.PLATFORM:name}, files={name:b"fixture"})
        row, = self.rows()
        self.assertEqual(self.client.post(BASE+"/apply", json=[row]).status_code, 400)
        row["trust"] = row["digest"]
        self.assertEqual(self.client.post(BASE+"/apply", json=[row], headers={"origin":"https://example.invalid"}).status_code, 403)
        self.assertEqual(self.client.post(BASE+"/apply", json=[row]).status_code, 200)
        (mods.library(self.tools)/"example"/name).write_bytes(b"changed")
        self.assertEqual(self.client.post(BASE+"/apply", json=[row]).status_code, 400)
        asset = mods.state(self.tools)["active"][0]["native"]
        self.assertEqual(Path(asset).suffix, Path(name).suffix)
        self.assertEqual((self.tools/"external-files"/asset).read_bytes(), b"fixture")
        self.assertEqual(self.client.get(BASE+"/file/"+asset).status_code, 404)

    def test_media_and_bundle_references(self):
        for bad in ["../outside.wav", "spoof.html", "file:evil.wav", "NUL.wav"]:
            self.assertEqual(self.pack(scenes={"intro":{"text":"X","music":bad}}).status_code,400)
        self.assertEqual(self.pack(menu=[{"scene":"missing", "title":"Absent"}]).status_code,400)
        source = "a"*64
        # Desktop keys stay converted source digests. Game asset paths are for phone players.
        self.assertEqual(self.pack(files={"art.bundle":b"UnityFS\0fake"},
                                   bundles={mods.PLATFORM:{"ui)art":"art.bundle"}}).status_code,400)
        result = self.pack(files={"audio.wav":b"audio","art.bundle":b"UnityFS\0fake"},
                           scenes={"intro":{"text":"X","music":"audio.wav"}},
                           bundles={mods.PLATFORM:{source:"art.bundle"}})
        self.assertEqual(result.status_code,200)
        self.assertEqual(self.client.post(BASE+"/apply", json=self.rows()).status_code,200)
        mod = mods.state(self.tools)["active"][0]
        self.assertEqual(mod["bundles"][source], mod["assets"]["art.bundle"])
        url = BASE+"/file/"+mod["assets"]["audio.wav"]
        self.assertEqual(self.client.get(BASE+"/play/example/intro").status_code,404)
        self.assertEqual(self.client.get(url).status_code,404)
        self.assertIn(mod["assets"]["audio.wav"].encode(), (self.tools/"external-scenes.bin").read_bytes())
        self.assertEqual((self.tools/"external-files"/mod["assets"]["audio.wav"]).read_bytes(), b"audio")
        self.client.post(BASE+"/apply",json=[])
        self.assertEqual(self.client.get(url).status_code,404)


class Tables(unittest.TestCase):
    def test_event_quest_slots(self):
        rows = [[12, 1, 104], [12, 3, 120], [13, 1, 105]]
        cols = [(0, "int", "EventQuestSequenceId"), (1, "int", "SortOrder"), (2, "int", "QuestId")]

        def add(order, quest):
            patch = dict(insert=dict(EventQuestSequenceId=12, SortOrder=order, QuestId=quest))
            tables._edit(rows, cols, patch, "m_event_quest_sequence")

        add(2, 111)
        add(4, 125)
        self.assertEqual(rows, [[12, 1, 104], [12, 2, 111], [12, 3, 120], [12, 4, 125], [13, 1, 105]])
        for conflict in [(4, 130), (5, 104)]:
            with self.assertRaisesRegex(ValueError, "Duplicate (slot|quest)"):
                add(*conflict)
        change = dict(insert={}, clone=False, match={"QuestId": 125}, set={"SortOrder": 2})
        with self.assertRaisesRegex(ValueError, "Duplicate slot"):
            tables._edit(rows, cols, change, "m_event_quest_sequence")
        self.assertEqual(rows[-2], [12, 4, 125])
        change["set"]["SortOrder"] = 0
        tables._edit(rows, cols, change, "m_event_quest_sequence")
        self.assertEqual(rows[0], [12, 0, 125])

    def test_wave_music_and_scene_order(self):
        cols = [(0, "int", "QuestSceneId"), (1, "int", "StartWaveNumber"), (2, "int", "BgmId")]
        rows = [[123, 1, 100], [123, 3, 200], [987, 1, 300]]

        def clone(wave):
            patch = dict(insert={}, clone=True, match={"QuestSceneId": 123, "StartWaveNumber": wave},
                         set={"QuestSceneId": 456})
            tables._edit(rows, cols, patch, "m_battle_quest_scene_bgm")

        clone(3)
        clone(1)
        self.assertEqual(rows, [[123, 1, 100], [123, 3, 200], [456, 1, 100], [456, 3, 200], [987, 1, 300]])
        with self.assertRaisesRegex(ValueError, "Duplicate slot"):
            clone(1)

    def test_quest_indexes_stay_searchable(self):
        # The game looks up the boss preview by scene ID, including when the
        # ID is lower than the last built-in battle. Test inserts in both directions.
        for name, key in (("m_quest", "QuestId"), ("m_quest_scene", "QuestSceneId"),
                          ("m_quest_scene_battle", "QuestSceneId"),
                          ("m_battle_quest_scene_bgm_set_group", "QuestSceneId")):
            with self.subTest(table=name):
                rows = [[120001, 412], [333005002, 743]]
                cols = [(0, "int", key), (1, "int", "Value")]
                clone = dict(insert={}, clone=True, match={key: 120001}, set={key: 9200111})
                tables._edit(rows, cols, clone, name)
                tables._edit(rows, cols, dict(insert={key: 1, "Value": 99}), name)
                self.assertEqual(rows, [[1, 99], [120001, 412], [9200111, 412], [333005002, 743]])
                with self.assertRaisesRegex(ValueError, "already exists"):
                    tables._edit(rows, cols, clone, name)

    def test_multiple_schedules_per_quest(self):
        rows = [[30, 1], [30, 3], [40, 1]]
        cols = [(0, "int", "QuestId"), (1, "int", "QuestScheduleId")]
        patch = dict(insert={"QuestId": 30, "QuestScheduleId": 2})
        tables._edit(rows, cols, patch, "m_quest_schedule_correspondence")
        self.assertEqual(rows, [[30, 1], [30, 2], [30, 3], [40, 1]])
        with self.assertRaisesRegex(ValueError, "Duplicate slot"):
            tables._edit(rows, cols, patch, "m_quest_schedule_correspondence")

    def test_edit_clone_and_insert(self):
        rows = [[1, "one", True]]
        cols = [(0, "int", "Id"), (1, "string", "Name"), (2, "bool", "Visible")]

        def edit(**patch):
            tables._edit(rows, cols, dict({"match":{"Id":1},"set":{},"clone":False,"insert":{}},**patch))

        edit(set={"Id":2},clone=True)
        edit(insert={"Id":3,"Name":"three","Visible":True})
        edit(match={"Name":"one"},set={"Visible":False})
        self.assertEqual(rows,[[1,"one",False],[2,"one",False],[3,"three",True]])
        for invalid in [dict(set={"Id":3},clone=True),dict(insert={"Id":4}),dict(set={"Unknown":1}),
                        dict(match={"Id":0}), dict(set={"Visible":1}),dict(set={"Id":2**32})]:
            with self.assertRaises(ValueError):
                edit(**invalid)

    def test_incomplete_catalog_does_not_leave_new_data(self):
        with tempfile.TemporaryDirectory() as tmp:
            tools = Path(tmp)
            path = tools/"master"
            path.write_bytes(b"clean")
            def reapply():
                path.write_bytes(b"modified")
                (tools/"challenges.json").write_bytes(b"modified")
                raise SystemExit("Missing text assets")
            challenges = types.SimpleNamespace(_loaded_files=lambda:[path], _copies=dict, _state=dict,
                                                applied_challenges=dict, reapply=reapply)
            config = types.SimpleNamespace(find_master_data_bin=lambda:path)
            runtime = types.SimpleNamespace(fingerprint=lambda _: "hash", prepare_data=lambda:None)
            with patch.dict(sys.modules, android_runtime=runtime, android_challenges=challenges,
                            android_patcher=types.SimpleNamespace(folder=lambda:tools),
                            web=types.SimpleNamespace(config=config)):
                with self.assertRaises(SystemExit):
                    tables.rebuild([], lambda:self.fail("published failed update"))
            self.assertIsNone(tables.candidate.get())
            self.assertEqual(path.read_bytes(), b"clean")
            self.assertFalse((tools/"challenges.json").exists())


if __name__ == "__main__":
    unittest.main()
