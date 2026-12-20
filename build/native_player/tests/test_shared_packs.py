"""Exercise the same release archive through each local player's actual manager."""
import hashlib
import io
import json
import os
from pathlib import Path
import sys
import struct
import tempfile
import types
import unittest
from unittest.mock import patch
import zipfile

from fastapi import FastAPI
from fastapi.testclient import TestClient

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "build"))
import mod_pack
import external_mods as mods
from external_mods import pages
from external_mods.manifest import MOBILE, PLATFORMS
from mod_fixtures import field_spec, manifest, pixel

BASE = "/external-mods"


def archive(manifest, files=None):
    out = io.BytesIO()
    with zipfile.ZipFile(out, "w") as dest:
        dest.writestr("mod.json", json.dumps(manifest))
        for name, data in (files or {}).items():
            dest.writestr(name, data)
    return out.getvalue()


def field_files(manifest):
    """Unregistered program and media, with test-only material and room fingerprints."""
    def entry(name, kind, payload):
        return struct.pack("<I", len(name)) + name.encode() + struct.pack("<II", kind, len(payload)) + payload

    # (memory (export "memory") 1 16) (func (export "field") (param i32) (result i32) local.get 0)
    program = bytes.fromhex("0061736d01000000 01060160017f017f 03020100 050401010110 "
                            "071202066d656d6f72790200056669656c640000 0a0601040020000b")
    png = pixel(16)
    stage = manifest["stage"]
    files = {stage["program"]: program}
    images = {stage["banner"]} | {a["portrait"] for s in stage["scenes"]
                                  for a in s.get("actors", []) if a.get("portrait")}
    data = b"RFS1" + b"".join(entry(k, 1, png) for k in sorted(images))
    templates = mods.stages.templates()
    for platform in PLATFORMS:
        material = (platform + " material").encode()
        templates[platform]["shader"] = hashlib.sha256(material).hexdigest()
        data += entry("material/" + platform, 6, material)
        if platform in MOBILE:
            room = (platform + " room").encode()
            files[stage["maps"][platform]] = room
            templates[platform]["room"]["sha256"] = hashlib.sha256(room).hexdigest()
    files[stage["file"]] = data
    return files, templates


class SharedPacks(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        runtime = types.SimpleNamespace(LIVE_SAFE=frozenset(),
                                        write_json=lambda p, data: p.write_text(json.dumps(data)))
        config = types.SimpleNamespace(GAME_DB_PATH=self.root / "game.db", DATA_DIR=self.root)
        self.enterContext(patch.dict(sys.modules, android_runtime=runtime,
                                     web=types.SimpleNamespace(config=config)))
        (self.root/"base.html").write_text("{% block content %}{% endblock %}")
        self.enterContext(patch.object(pages, "SHARED_TEMPLATES", self.root))

    def player(self, platform, served=False):
        app = FastAPI()
        app.state.served = served
        tools = self.root / platform / "tools"
        tools.mkdir(parents=True, exist_ok=True)
        pages.install(app, tools, platform)
        return TestClient(app, headers={"origin": "http://testserver"}), tools

    def source(self, spec, **media):
        parent = self.root / "source"
        parent.mkdir()
        (parent / "mod.json").write_text(json.dumps(spec))
        for name, contents in media.items():
            (parent / name).write_bytes(contents)
        return parent

    def variants(self):
        return manifest("variant", options=dict(station=dict(type="text", label="Value", default="Alpha")),
                        menu=[dict(title="Entry", scene="window")],
                        scenes=dict(window=dict(text="{station}", image="platform.png")),
                        variants={p: {"platform.png": "platform-small.png"} for p in MOBILE})

    def test_game_program_round_trip(self):
        program = bytes.fromhex("0061736d01000000 01060160017f017f 03020100 050401010110 "
                                "071202066d656d6f72790200056669656c640000 0a0601040020000b")
        controls = dict(file="controls.wasm", actor="hero", animations=[dict(clip="wave", state="idle")],
                        costumes=[dict(parts=[dict(source="body", target="coat")])])
        spec = manifest("controls", gameProgram=controls)
        path = self.root / "controls.zip"
        mod_pack.build(self.source(spec, **{"controls.wasm": program}), path)
        target = self.root / "game-v1.bin"
        for platform in PLATFORMS:
            with self.subTest(platform=platform):
                client, _ = self.player(platform)
                def upload(data):
                    return client.post(BASE+"/import", files={"file": (path.name, data)})
                for bad in (b"native", program + b"\x08\x01\0", program[:16] + b"\x02\x01\x01" + program[16:]):
                    self.assertEqual(upload(archive(spec, {"controls.wasm": bad})).status_code, 400)
                self.assertEqual(upload(path.read_bytes()).json(), {"id": "controls"})
                item, = client.get(BASE+"/library").json()["mods"]
                row = dict(id=item["id"], digest=item["digest"], enabled=True, values={})
                self.assertEqual(client.post(BASE+"/apply", json=[row]).status_code, 200)
                encoded = struct.pack("<4s64sII64s64sI64s64sI", b"RGH1", b"hero", 1, 1,
                                      b"wave", b"idle", 1, b"body", b"coat", 0) + program
                self.assertEqual(target.read_bytes(), encoded)
                row["enabled"] = False
                self.assertEqual(client.post(BASE+"/apply", json=[row]).status_code, 200)
                self.assertFalse(target.exists())

    def test_game_program_abi_2_with_images(self):
        program = bytes.fromhex("0061736d01000000 01060160017f017f 03020100 050401010110 "
                                "071202066d656d6f72790200056669656c640000 0a0601040020000b")
        badge, dash = pixel(1), pixel(2)
        controls = dict(file="controls.wasm", abi=2, images=["badge.png", "dash.png"])
        spec = manifest("pictures", gameProgram=controls)
        path = self.root / "pictures.zip"
        media = {"controls.wasm": program, "badge.png": badge, "dash.png": dash}
        mod_pack.build(self.source(spec, **media), path)
        target = self.root / "game-v1.bin"
        for platform in PLATFORMS:
            with self.subTest(platform=platform):
                client, _ = self.player(platform)
                def upload(data):
                    return client.post(BASE+"/import", files={"file": (path.name, data)})
                for name, bad in (("badge.png", b"GIF89a" + badge[6:]), ("dash.png", badge + bytes(256 * 1024)),
                                  ("dash.png", badge[:16] + struct.pack(">II", 513, 1) + badge[24:])):
                    self.assertEqual(upload(archive(spec, {**media, name: bad})).status_code, 400)
                self.assertEqual(upload(path.read_bytes()).json(), {"id": "pictures"})
                item, = client.get(BASE+"/library").json()["mods"]
                row = dict(id=item["id"], digest=item["digest"], enabled=True, values={})
                self.assertEqual(client.post(BASE+"/apply", json=[row]).status_code, 200)
                encoded = (struct.pack("<4s64sIII", b"RGH2", b"", 0, 0, 2) + struct.pack("<I", len(badge)) + badge
                           + struct.pack("<I", len(dash)) + dash + program)
                self.assertEqual(target.read_bytes(), encoded)
                row["enabled"] = False
                self.assertEqual(client.post(BASE+"/apply", json=[row]).status_code, 200)
                self.assertFalse(target.exists())

    def test_game_program_abi_and_image_rules(self):
        parsed = mods.parse(json.dumps(manifest("old", gameProgram=dict(file="a.wasm"))), "android")
        self.assertEqual(parsed.gameProgram.abi, 1)
        self.assertNotIn("abi", parsed.resolve(parsed.settings({}), "android")["gameProgram"])
        for data in (dict(file="a.wasm", abi=3), dict(file="a.wasm", images=["a.png"]),
                     dict(file="a.wasm", abi=1, images=["a.png"]), dict(file="a.wasm", abi=2, images=["a.png"] * 2),
                     dict(file="a.wasm", abi=2, images=["a.jpg"]), dict(file="a.wasm", abi=2, images=["../a.png"]),
                     dict(file="a.wasm", abi=2, images=["i%d.png" % i for i in range(17)])):
            with self.subTest(spec=data), self.assertRaises(ValueError):
                mods.parse(json.dumps(manifest("invalid", gameProgram=data)), "android").resources("android")
        from external_mods import game
        game.images([("a.png", pixel(1))] * 16)
        for files in ([("a.png", pixel(1)[:30])], [("a.png", pixel(1)[:16] + struct.pack(">II", 0, 1) + pixel(1)[24:])],
                      [("a.png", pixel(1)[:16] + struct.pack(">II", 512, 512) + pixel(1)[24:])] * 5):
            with self.subTest(files=len(files)), self.assertRaises(ValueError):
                game.images(files)

    def test_game_program_requires_a_bounded_allowlist(self):
        for data in (dict(file="../bad.wasm"), dict(file="native.dll"),
                     dict(file="a.wasm", animations=[dict(clip="wave")]),
                     dict(file="a.wasm", actor="hero", animations=[dict(clip="wave")]*17),
                     dict(file="a.wasm", actor="hero", costumes=[dict(parts=[dict(source="a", target="a")])])):
            with self.subTest(spec=data), self.assertRaises(ValueError):
                mods.parse(json.dumps(manifest("invalid", gameProgram=data)), "android")

    def test_menu_toggle_and_text_substitution(self):
        path = self.root / "test.zip"
        source = self.source(manifest("toggle", options={
            "visitor": dict(label="Text", type="text", default="Sol"),
            "show-entry": dict(label="Visible", type="toggle", default=True)},
            menu=[dict(title="Menu", scene="start", when="show-entry")],
            scenes=dict(start=dict(text="Value {visitor}", choices=dict(a="First", b="Second")),
                        a=dict(text="Result A"), b=dict(text="Result B"))))
        mod_pack.build(source, path)
        with zipfile.ZipFile(path) as archive:
            self.assertEqual(archive.namelist(), ["mod.json"])
        for platform in PLATFORMS:
            with self.subTest(platform=platform):
                client, tools = self.player(platform)
                upload = client.post(BASE+"/import", files={"file": (path.name, path.read_bytes())})
                self.assertEqual(upload.json(), {"id": "toggle"})
                item, = client.get(BASE+"/library").json()["mods"]
                self.assertEqual(item["values"], {"visitor": "Sol", "show-entry": True})
                row = dict(id=item["id"], digest=item["digest"], enabled=True,
                           values={**item["values"], "visitor": "Nova"})
                self.assertEqual(client.post(BASE+"/apply", json=[row]).status_code, 200)
                index = tools / "external-scenes.bin"
                story = index.read_bytes()
                for text in (b"Menu", b"Value Nova", b"First", b"Second", b"Result A", b"Result B"):
                    self.assertIn(text, story)
                row["values"]["show-entry"] = False
                self.assertEqual(client.post(BASE+"/apply", json=[row]).status_code, 200)
                self.assertFalse(index.exists())

    def test_one_zip_four_players(self):
        path = self.root / "release.zip"
        source_dir = self.source(self.variants(), **{"platform.png": pixel(1), "platform-small.png": pixel(2)})
        reports = mod_pack.build(source_dir, path)
        self.assertEqual(len(reports), 4)
        raw = path.read_bytes()
        mod_pack.build(source_dir, path)
        self.assertEqual(raw, path.read_bytes())
        with zipfile.ZipFile(path) as z:
            self.assertEqual(set(z.namelist()), {"mod.json", "platform.png", "platform-small.png"})
        indices = {}
        for platform in PLATFORMS:
            with self.subTest(platform=platform):
                client, tools = self.player(platform)
                out = client.post(BASE+"/import", files={"file": ("release.zip", raw)})
                self.assertEqual(out.json(), {"id": "variant"})
                item, = client.get(BASE+"/library").json()["mods"]
                self.assertFalse(item["enabled"])
                self.assertEqual(item["values"], {"station": "Alpha"})
                self.assertEqual("from Files" in client.get(BASE).text, platform in MOBILE)
                selected = "platform-small.png" if platform in MOBILE else "platform.png"
                source = mods.library(tools, platform) / item["id"]
                self.assertEqual({p.name for p in source.iterdir()}, {"mod.json", selected})
                row = dict(id=item["id"], digest=item["digest"], enabled=True, values={"station": "Pier 7"})
                self.assertEqual(client.post(BASE+"/apply", json=[row]).json(), {"rebuilt": False})
                index = tools / "external-scenes.bin"
                indices[platform] = index.read_bytes()
                self.assertTrue(indices[platform].startswith(b"RCS2"))
                self.assertIn(b"Pier 7", indices[platform])
                digest = hashlib.sha256((source_dir / selected).read_bytes()).hexdigest()
                self.assertIn(digest.encode(), indices[platform])
                self.assertEqual((tools/"external-files"/(digest+".png")).read_bytes(), (source_dir/selected).read_bytes())
                self.assertEqual(client.post(BASE+"/remove", json=row).status_code, 400 if platform in MOBILE else 404)
                row["enabled"] = False
                self.assertEqual(client.post(BASE+"/apply", json=[row]).status_code, 200)
                self.assertFalse(index.exists())
                if platform in MOBILE:
                    self.assertEqual(client.post(BASE+"/remove", json=row, headers={"origin": "http://other"}).status_code, 403)
                    self.assertEqual(client.post(BASE+"/remove", json=dict(row, digest="stale")).status_code, 400)
                    self.assertEqual(client.post(BASE+"/remove", json=row).status_code, 200)
                    self.assertFalse(source.exists())
                    self.assertEqual(client.post(BASE+"/import", files={"file": ("release.zip", raw)}).status_code, 200)
                self.assertEqual(client.get(BASE+"/library").json()["mods"][0]["values"], row["values"])
        self.assertEqual(indices["windows"], indices["linux"])
        self.assertEqual(indices["ios"], indices["android"])
        self.assertNotEqual(indices["windows"], indices["ios"])

    def test_review_update_restore_and_remove(self):
        for platform in PLATFORMS:
            with self.subTest(platform=platform):
                client, tools = self.player(platform)

                def item():
                    return client.get(BASE + "/library").json()["mods"][0]

                def upload(version, review="", **overrides):
                    mod = dict(api=1, id="crossing", name="Crossing", version=version, author="Local",
                               menu=[dict(title="Trip", scene="start")],
                               options=dict(place=dict(label="Stop", type="text", default="Bay")),
                               scenes={"start": {"text": version + " {place}"}})
                    mod.update(overrides)
                    return client.post(BASE + "/import", params=dict(review=review),
                                       files={"file": ("test.zip", archive(mod))})

                def apply(row, enabled=True):
                    return client.post(BASE + "/apply", json=[dict(id=row["id"], enabled=enabled,
                                                      digest=row["digest"], values={"place": "Pier 7"})])

                self.assertEqual(upload("1").status_code, 200)
                first = item()
                self.assertEqual(apply(first).status_code, 200)
                index = tools / "external-scenes.bin"
                original = index.read_bytes()
                self.assertIn(b"1 Pier 7", original)
                proposal = upload("2").json()
                self.assertEqual(proposal["current"]["version"], "1")
                self.assertEqual(proposal["incoming"]["version"], "2")
                self.assertEqual(proposal["active"], first["digest"])
                self.assertEqual(item()["version"], "1")
                # A second POST must be bound to the exact previous and incoming files.
                review = proposal["review"]
                self.assertEqual(upload("2", review, author="Changed").status_code, 400)
                self.assertEqual(upload("2", review).json(), {"id": "crossing"})
                second = item()
                self.assertTrue(second["changed"])
                self.assertEqual(second["previous"]["digest"], first["digest"])
                self.assertEqual(second["values"], {"place": "Pier 7"})
                self.assertEqual(index.read_bytes(), original)
                self.assertEqual(apply(first).status_code, 400)
                self.assertEqual(upload("3").status_code, 400)
                self.assertEqual(apply(second).status_code, 200)
                self.assertIn(b"2 Pier 7", index.read_bytes())
                self.assertFalse(item()["changed"])
                undo = dict(id="crossing", digest=second["digest"], prior=first["digest"])
                self.assertEqual(client.post(BASE+"/restore", json=undo,
                                           headers={"origin":"http://other"}).status_code, 403)
                self.assertEqual(client.post(BASE+"/restore", json=dict(undo, prior="bad")).status_code, 400)
                self.assertEqual(client.post(BASE+"/restore", json=undo).status_code, 200)
                self.assertEqual(client.post(BASE+"/restore", json=undo).status_code, 400)
                self.assertIn(b"2 Pier 7", index.read_bytes())
                self.assertEqual(item()["digest"], first["digest"])
                self.assertEqual(apply(item()).status_code, 200)
                self.assertEqual(index.read_bytes(), original)
                third = upload("3").json()
                self.assertEqual(third["previous"]["version"], "2")
                self.assertEqual(upload("3", third["review"]).status_code, 200)
                root = mods.library(tools, platform)
                self.assertEqual(len(list(root.glob(".previous-*"))), 1)
                self.assertEqual(item()["previous"]["digest"], first["digest"])
                if platform in MOBILE:
                    current = item()
                    self.assertEqual(apply(current, False).status_code, 200)
                    row = dict(id="crossing", digest=current["digest"], enabled=False, values=current["values"])
                    self.assertEqual(client.post(BASE+"/remove", json=row).status_code, 400)
                    self.assertEqual(client.post(BASE+"/remove", json=row,
                                                 params=dict(prior=first["digest"])).status_code, 200)
                    self.assertFalse(list(root.iterdir()))

    def test_update_failure_keeps_files_and_never_trusts_a_replacement(self):
        client, tools = self.player("windows")
        root = mods.library(tools, "windows")
        source = root / "native"
        manifest = dict(api=1, id="native", name="Native", author="Test", version="1",
                        native=dict(windows="module.dll"))

        def send(data, review="", origin="http://testserver"):
            zipdata = archive(manifest, {"module.dll": data})
            return client.post(BASE + "/import", params=dict(review=review), headers={"origin": origin},
                               files={"file": ("test.zip", zipdata)})

        self.assertEqual(send(b"old").status_code, 200)
        (source / "unpublished.txt").write_text("author notes")
        self.assertEqual(send(b"new").status_code, 400)
        self.assertEqual((source / "unpublished.txt").read_text(), "author notes")
        (source / "unpublished.txt").unlink()
        proposal = send(b"new").json()
        token = proposal["review"]
        self.assertEqual(send(b"new", token, "http://other").status_code, 403)
        rename = Path.rename

        def fail_once(src, dest):
            if dest == source and src.parent.name.startswith(".import-"):
                raise PermissionError("busy library")
            return rename(src, dest)

        with patch.object(Path, "rename", fail_once):
            self.assertEqual(send(b"new", token).status_code, 400)
        self.assertEqual((source / "module.dll").read_bytes(), b"old")
        self.assertEqual(send(b"new", token).status_code, 200)
        self.assertEqual((source / "module.dll").read_bytes(), b"new")
        row = dict(id="native", digest=proposal["incoming"]["digest"], values={},
                   enabled=True, trust=proposal["current"]["digest"])
        self.assertEqual(client.post(BASE + "/apply", json=[row]).status_code, 400)
        prior = next(root.glob(".previous-*"))
        (prior / "module.dll").write_bytes(b"edited")
        self.assertEqual(send(b"third").status_code, 400)
        self.assertEqual(client.post(BASE + "/restore", json=dict(id="native", digest=row["digest"],
                                           prior=row["trust"])).status_code, 400)
        self.assertEqual((source / "module.dll").read_bytes(), b"new")

    def test_required_plugin_blocks_entire_quest(self):
        mod = field_spec()
        # A previous release has only a Windows plugin.
        mod.pop("stage")
        mod["native"] = {"windows": "previous.dll"}
        for platform in ("linux", "android", "ios"):
            client, tools = self.player(platform)
            out = client.post(BASE+"/import", files={"file": ("test.zip", archive(mod))})
            self.assertEqual(out.status_code, 400)
            self.assertIn("native plugin", out.json()["detail"])
            self.assertFalse(list(mods.library(tools, platform).iterdir()))
            self.assertFalse((tools / mods.SETTINGS).exists())
            self.assertFalse((tools / "external-scenes.bin").exists())

    def test_external_field_targets_and_admission(self):
        config = field_spec()
        config.update(id="test-author", name="A Different Field")
        stage = config["stage"]
        files, templates = field_files(config)
        self.enterContext(patch.object(mods.stages, "templates", return_value=templates))
        desktop = mods.parse(json.dumps(config), "windows")
        expected = desktop.resolve(desktop.settings({}), "windows")["patches"]
        for platform in PLATFORMS:
            with self.subTest(platform=platform):
                client, tools = self.player(platform)
                root = mods.library(tools, platform)
                wrong = [{stage["file"]: b"old format"}, {stage["file"]: files[stage["file"]][:-1]},
                         {stage["program"]: b"bad program"}, {stage["program"]: files[stage["program"]] + b"\x08\x01\0"},
                         {stage["program"]: files[stage["program"]].replace(b"field", b"other")},
                         {stage["file"]: files[stage["file"]].replace(platform.encode() + b" material",
                                                                     platform.encode() + b" invalid!")}]
                if platform in MOBILE:
                    wrong.append({stage["maps"][platform]: b"wrong map"})
                for bad in wrong:
                    raw = archive(config, {**files, **bad})
                    r = client.post(BASE+"/import", files={"file": ("wrong.zip", raw)})
                    self.assertEqual(r.status_code, 400, r.text)
                    self.assertFalse(list(root.iterdir()))
                    self.assertFalse((tools / mods.SETTINGS).exists())
                key = mods.install_pack(tools, io.BytesIO(archive(config, files)), platform)
                selected = {"mod.json", stage["file"], stage["program"]}
                if platform in MOBILE:
                    selected.add(stage["maps"][platform])
                self.assertEqual({p.name for p in (root/key).iterdir()}, selected)
                mod, _, assets = mods.read_pack(root/key, platform=platform)
                for name in (stage["file"], stage["program"]):
                    self.assertEqual(assets[name], hashlib.sha256(files[name]).hexdigest() + Path(name).suffix)
                row, = mods.catalog(tools, platform)["mods"]
                self.assertTrue(row["field"])
                self.assertIsNone(row["native"])
                self.assertEqual(row["values"], {"number": 60, "flag": False})
                patches = mod.resolve(row["values"], platform)["patches"]
                self.assertEqual([p for p in patches if p["insert"]], expected)
                extra = [p for p in patches if not p["insert"]]
                self.assertEqual([p["match"]["QuestSceneId"] for p in extra],
                                 [1, 3] if platform in MOBILE else [])

    def test_malformed_field_data(self):
        config = field_spec()
        stage = mods.parse(json.dumps(config), "android").stage
        files, templates = field_files(config)
        code = files[stage.program]
        for broken in (code[:-1] + b"\0", code.replace(b"\x0a\x06\x01", b"\x0a\x06\x02"),
                       code.replace(b"\x05\x04\x01\x01\x01\x10", b"\x05\x04\x01\x01\x01\x00"),
                       code[:8] + b"\x02\x01\0" + code[8:],
                       code[:16] + b"\x02\x01\x01" + code[16:]):
            with self.assertRaises(ValueError):
                mods.fields.program(broken)
        data = files[stage.file]
        path = self.root / "broken.stage"
        for broken in (data.replace(b"IDAT", b"IDAZ", 1), data + struct.pack("<I3sII", 3, b"rig", 5, 4) + b"\0"*4,
                       data + struct.pack("<I4sII", 4, b"deck", 4, 4) + struct.pack("<I", 1)):
            path.write_bytes(broken)
            with self.assertRaises(ValueError):
                mods.fields.archive(path, stage, "android", templates["android"]["shader"])

    def test_replacing_old_phone_scene(self):
        config = field_spec()
        files, templates = field_files(config)
        self.enterContext(patch.object(mods.stages, "templates", return_value=templates))
        for platform in MOBILE:
            client, tools = self.player(platform)
            root = mods.library(tools, platform)
            stage = config["stage"]
            old = dict(config, version="1", native={"windows": "old.dll"},
                       stage=dict(runtime="old-runtime", file="one.stage", maps=stage["maps"]))
            old_files = {"one.stage": b"old", stage["maps"][platform]: b"old room"}
            with self.assertRaisesRegex(ValueError, "built-in scene"):
                mods.install_pack(tools, io.BytesIO(archive(old, old_files)), platform)
            folder = root / old["id"]
            folder.mkdir()
            (folder / "mod.json").write_text(json.dumps(old))
            for name, data in old_files.items():
                (folder / name).write_bytes(data)
            for _ in range(2):
                with self.assertRaisesRegex(ValueError, "built-in scene"):
                    mods.read_pack(folder, self.root, platform=platform)
            payload = {"file": ("upgrade.zip", archive(config, files))}
            review = client.post(BASE+"/import", files=payload).json()
            self.assertEqual(review["current"]["version"], "1")
            out = client.post(BASE+"/import", params={"review": review["review"]}, files=payload)
            self.assertEqual(out.json(), {"id": config["id"]})
            row, = mods.catalog(tools, platform)["mods"]
            self.assertEqual(row["previous"]["version"], "1")
            self.assertEqual(row["version"], config["version"])

    def test_field_ownership_and_collisions(self):
        config = field_spec()
        mod = mods.parse(json.dumps(config), "windows")
        stage = mod.stage
        frozen = mod.resolve(mod.settings({"flag": True, "number": 35}), "windows")
        stage.bind(mod, frozen)
        self.assertEqual(frozen["stage"]["inputs"], [1, 35])
        frozen["assets"] = {stage.file: "1"*64+".stage", stage.program: "2"*64+".wasm"}
        for table in ("m_event_quest_chapter", "m_event_quest_sequence_group", "m_event_quest_sequence",
                      "m_quest", "m_quest_scene", "m_quest_scene_battle"):
            wrong = dict(frozen, patches=[r for r in frozen["patches"] if r["table"] != table])
            with self.assertRaisesRegex(ValueError, "own"):
                stage.bind(mod, wrong)
        another = dict(frozen, id="second", name="Second", stage=dict(frozen["stage"]))
        with self.assertRaisesRegex(ValueError, "chapter or quest"):
            mods.stages.index([frozen, another])
        another["stage"].update(chapter=7777, quest=999777)
        with self.assertRaisesRegex(ValueError, "quest scene"):
            mods.stages.index([frozen, another])
        another["stage"]["scenes"] = [dict(s, id=9997770+i) for i, s in enumerate(frozen["stage"]["scenes"])]
        both = mods.stages.index([frozen, another])
        self.assertEqual(both[:8], b"RFI1\x02\0\0\0")
        self.assertIn(b"Second", both)

    def test_phone_map_slots_and_options(self):
        # Keep the catalog format and the scene index real. Android and iOS
        # name the same room differently, even for an identical quest ID.
        def field(key, value):
            return bytes([key * 8 + 2, len(value)]) + value

        mod = mods.parse(json.dumps(field_spec()), "android")
        active = mod.resolve(mod.settings({"flag": True, "number": 35}), "android")
        mod.stage.bind(mod, active)
        active["assets"] = {mod.stage.file: "1"*64+".stage", mod.stage.program: "2"*64+".wasm"}
        profile = mods.stages.templates()
        assets = self.root/"assets"
        config = types.SimpleNamespace(ASSETS_DIR=assets, REVISIONS_DIR=assets/"revisions",
                                       find_master_data_bin=lambda: assets/"20240404193219.bin.e")
        self.enterContext(patch.dict(sys.modules, web=types.SimpleNamespace(config=config)))
        self.enterContext(patch.object(mods.stages, "templates", return_value=profile))
        for platform in ("android", "ios"):
            with self.subTest(platform=platform):
                _, tools = self.player(platform)
                cache = tools/"external-files"
                cache.mkdir()
                room = profile[platform]["room"]
                data = (platform + " map").encode()
                room["sha256"] = hashlib.sha256(data).hexdigest()
                source = cache/(room["sha256"] + ".map")
                source.write_bytes(data)
                key = platform + "_slot"
                record = field(3, room["path"].encode()) + field(11, key.encode())
                folder = config.REVISIONS_DIR/"0"
                if platform == "ios":
                    folder /= platform
                folder.mkdir(parents=True)
                listing = folder/"list.bin"
                listing.write_bytes(field(2, record))
                changes = dict(mods.stages.prepare(tools, platform, [active], []))
                index = tools/mods.stages.INDEX
                enabled = assets.parent/"external-mod-scenes"/platform/"enabled.json"
                self.assertEqual(changes[index], mods.stages.index([active]))
                self.assertIn(struct.pack("<IIII", 2, 1, 35, 3), changes[index])
                self.assertIn(b"Subtitle", changes[index])
                self.assertEqual(changes[index][:4], b"RFI1")
                slot, = json.loads(changes[enabled])["enabled"]
                package = enabled.parent/(slot+"."+platform)
                info = json.loads((package/"pack.json").read_bytes())
                self.assertEqual(info["list_md5"], hashlib.md5(listing.read_bytes()).hexdigest())
                self.assertEqual(info["bundles"][key]["crc"], room["crc"])
                self.assertEqual((package/"bundles"/(key+".assetbundle")).read_bytes(), data)
                self.assertEqual(dict(mods.stages.prepare(tools, platform, [active], [active])), changes)
                removed = dict(mods.stages.prepare(tools, platform, [], [active]))
                self.assertIsNone(removed[index])
                self.assertEqual(json.loads(removed[enabled])["enabled"], [])
                source.write_bytes(b"changed")
                with self.assertRaisesRegex(ValueError, "event map changed"):
                    mods.stages.prepare(tools, platform, [active], [])
                self.assertEqual(listing.read_bytes(), field(2, record))

    def test_scene_indexes_rollback_together(self):
        book = self.root/"external-scenes.bin"
        maps = self.root/"enabled.json"
        scene = self.root/mods.stages.INDEX
        book.write_bytes(b"old story")
        maps.write_bytes(b"old maps")

        def fail_save():
            raise OSError("save failed")

        with self.assertRaisesRegex(OSError, "save failed"):
            mods.stories.publish(self.root, b"story", fail_save,
                                 [(maps, b"maps"), (scene, b"new stage")])
        self.assertEqual(book.read_bytes(), b"old story")
        self.assertEqual(maps.read_bytes(), b"old maps")
        self.assertFalse(scene.exists())

    @unittest.skipUnless(os.environ.get("REINCOMP_TEST_RECORD"), "requires a locally built release ZIP")
    def test_record_archive(self):
        path = Path(os.environ["REINCOMP_TEST_RECORD"])
        self.assertEqual(len(mod_pack.check(path)), 4)
        with zipfile.ZipFile(path) as z:
            manifest = json.loads(z.read("mod.json"))
            stage = manifest["stage"]
            self.assertEqual(set(z.namelist()), {"mod.json", stage["file"], stage["program"],
                                                 *stage["maps"].values()})
            self.assertEqual(z.read(stage["file"])[:4], b"RFS1")
            self.assertNotIn("native", manifest)
            mods.fields.program(z.read(stage["program"]))

    def test_media_selection_and_validation(self):
        mod = self.variants()
        mod["scenes"]["window"]["music"] = "train.wav"
        mod["variants"]["ios"]["train.wav"] = "chime.mp3"
        resources = mods.parse(json.dumps(mod), "ios").resources("ios")
        self.assertEqual(resources, {"platform.png": "platform-small.png", "train.wav": "chime.mp3"})
        for replacement in ({"extra.png": "foo.png"}, {"platform.png": "../a.png"},
                            {"platform.png": "driver.dll"}, {"train.wav": "train.jpg"},
                            {"platform.png": "Platform.png"}, {"train.wav": "nul.ogg"}):
            with self.subTest(replacement=replacement), self.assertRaises(ValueError):
                mods.parse(json.dumps(dict(mod, variants={"android": replacement})), "windows")
        with self.assertRaises(ValueError):
            mods.parse(json.dumps(mod), "unknown")
        client, tools = self.player("ios")
        partial = archive(mod, {"platform-small.png": b"abc", "train.wav": b"base"})
        result = client.post(BASE+"/import", files={"file": ("incomplete.zip", partial)})
        self.assertEqual(result.status_code, 400)
        self.assertIn("Missing chime.mp3", result.json()["detail"])
        self.assertFalse(list(mods.library(tools, "ios").iterdir()))

    def test_data_only_and_unavailable_desktop_features(self):
        data = dict(api=1, id="shared", name="Test", version="1", author="Tester",
                    options={"n": {"type": "slider", "label": "Count", "default": 3}},
                    patches=[{"table": "m_quest", "match": {"QuestId": 42}, "set": {"Stamina": {"option": "n"}}}])
        for platform in PLATFORMS:
            m = mods.parse(json.dumps(data), platform)
            self.assertEqual(m.resolve(m.settings({"n": 4}))["patches"][0]["set"], {"Stamina": 4})
            if platform in MOBILE:
                with self.assertRaises(ValueError):
                    mods.parse(json.dumps(dict(data, native={platform: "code.so"})), platform)
                with self.assertRaises(ValueError):
                    mods.parse(json.dumps(dict(data, bundles={"linux": {"a"*64: "data.bundle"}})), platform)
                remote, _ = self.player(platform, served=True)
                self.assertEqual(remote.get(BASE).status_code, 404)
                self.assertEqual(remote.post(BASE+"/apply", json=[]).status_code, 404)


if __name__ == "__main__":
    unittest.main()
