"""Picturebook packs use the same resolver and binary format on each player."""
import copy
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
import zipfile

ROOT = Path(__file__).resolve().parents[3]
sys.path[:0] = [str(ROOT / "build/native_player"), str(ROOT / "build")]
import external_mods as mods
from external_mods import stories
from external_mods.manifest import PLATFORMS
import mod_pack
import mod_kit
from mod_fixtures import pixel, manifest


class PicturebookTests(unittest.TestCase):
    def setUp(self):
        # Only geometry, cue limits and graph topology matter for this round trip.
        path = [[180, 554], [960, 554], [1380, 506], [2150, 506], [2550, 554], [3400, 554]]
        cues = [dict(y=280), dict(trigger="enter", zoom=121), dict(y=308, radius=125)]
        self.walk = dict(deck="a.png", actor="b.png", width=3584, spawn=285, guide="directions",
                         picturebook=dict(path=path, speed=270, frame="c.png"),
                         stops=[dict(scene=k, label=k, x=x, cue=c)
                                for k, x, c in zip("abc", (800, 1818, 3100), cues)])
        self.source = manifest(options=dict(directions=dict(type="toggle", label="Flag", default=False)),
                               menu=[dict(title="Entry", slot="subquests", scene="walk", direct=True)],
                               scenes=dict(walk=dict(text="", walk=self.walk), a=dict(text="", choices=dict(walk="A")),
                                           b=dict(text="B", choices=dict(walk="B")),
                                           c=dict(text="C", choices=dict(d="D", e="E")),
                                           d=dict(text="D"), e=dict(text="E")))
        self.folder = Path(self.enterContext(tempfile.TemporaryDirectory()))
        for i, name in enumerate(("a.png", "b.png", "c.png")):
            (self.folder / name).write_bytes(pixel(i))
        (self.folder / "mod.json").write_text(json.dumps(self.source))

    def record(self, platform="windows", **settings):
        mod = mods.parse(json.dumps(self.source), platform)
        _, _, assets = mods.read_pack(self.folder, platform=platform)
        return dict(mod.resolve(mod.settings(settings), platform), assets=assets)

    def test_same_archive_and_index_on_each_player(self):
        path = self.folder / "test.zip"
        mod_pack.build(self.folder, path)
        with zipfile.ZipFile(path) as archive:
            self.assertEqual(set(archive.namelist()), {"mod.json", *self.record()["assets"]})
        expected = stories.encode([self.record()])
        self.assertTrue(expected.startswith(b"RCS6"))
        for platform in PLATFORMS:
            self.assertEqual(expected, stories.encode([self.record(platform)]))

    def test_offline_tools_ship_no_projects(self):
        mod_kit.build(self.folder)
        html = (self.folder / "Picturebook.html").read_bytes()
        self.assertIn(b'id="picture"', html)
        self.assertIn(b'id="starter"', html)
        self.assertNotIn(b'<script src=', html)
        self.assertNotIn(b'base64,', html)
        self.assertNotIn(b'UEsDB', html)
        with zipfile.ZipFile(self.folder / "Gameplay-Creator-Kit.zip") as kit:
            self.assertEqual(kit.read("Picturebook.html"), html)
            self.assertIn("sdk/field/frame.h", kit.namelist())
            for name in kit.namelist():
                self.assertNotEqual(Path(name).name.lower(), "mod.json")
                self.assertFalse(name.startswith("mods/") or name.endswith((".zip", ".png", ".wav", ".wasm")))

    def test_minimal_assets(self):
        del self.walk["picturebook"]["frame"]
        (self.folder / "mod.json").write_text(json.dumps(self.source))
        path = self.folder / "test.zip"
        mod_pack.build(self.folder, path)
        with zipfile.ZipFile(path) as archive:
            self.assertEqual(set(archive.namelist()), {"mod.json", "a.png", "b.png"})

    def test_legacy_and_mixed_activations(self):
        picture = self.record()
        original = self.walk.pop("picturebook")
        cues = [s.pop("cue") for s in self.walk["stops"]]
        legacy = self.record()
        self.assertNotIn("picturebook", legacy["scenes"]["walk"]["walk"])
        self.assertNotIn("cue", legacy["scenes"]["walk"]["walk"]["stops"][0])
        self.assertTrue(stories.encode([legacy]).startswith(b"RCS5"))
        old = copy.deepcopy(legacy)
        self.assertTrue(stories.encode([legacy, picture]).startswith(b"RCS6"))
        self.assertEqual(old, legacy)
        self.walk["picturebook"] = original
        self.walk["stops"][0]["cue"] = cues[0]
        self.assertTrue(stories.encode([self.record()]).startswith(b"RCS6"))

    def test_bounds_and_options(self):
        result = self.record(directions=True)["scenes"]["walk"]["walk"]
        self.assertTrue(result["guide"])
        self.assertEqual(result["bounds"], [180, 3400])
        self.assertFalse(self.record()["scenes"]["walk"]["walk"]["guide"])
        self.assertEqual(result["stops"][1]["cue"]["trigger"], "enter")

    def test_reject_bad_path(self):
        for path in ([], [[40, 500]], [[180, 554], [180, 440]], [[300, 440], [290, 510]],
                     [[41, 500], [3150, 721]], [[41, 440], [3550, 500]],
                     [[40, 500], [200, 530]], [[41, 540], [3000, 440]],
                     [[x, 550] for x in range(40, 380)], [[40, True], [3300, 540]]):
            with self.subTest(path=path), self.assertRaises(ValueError):
                self.walk["picturebook"]["path"] = path
                self.record()

    def test_reject_invalid_marker_and_motion(self):
        for key, value in (("marker", "../mark.png"), ("frame", "http://test"), ("frame", "tide.wav"),
                           ("speed", 0), ("stride", 0), ("sequence", "no")):
            old = self.walk["picturebook"].get(key)
            self.walk["picturebook"][key] = value
            with self.subTest(field=key), self.assertRaises(ValueError):
                self.record()
            if old is None:
                del self.walk["picturebook"][key]
            else:
                self.walk["picturebook"][key] = old
        for change in (dict(y=-2), dict(zoom=151), dict(trigger="script"), dict(radius=0)):
            self.walk["stops"][0]["cue"] = change
            with self.assertRaises(ValueError):
                self.record()
        self.walk["stops"][0]["cue"] = {}
        del self.walk["picturebook"]
        with self.assertRaisesRegex(ValueError, "picturebook path"):
            self.record()


def make_index(sample):
    picture = sample.record()
    del sample.walk["picturebook"]
    for stop in sample.walk["stops"]:
        del stop["cue"]
    return stories.encode([sample.record(), picture])


def native(compiler):
    sample = PicturebookTests()
    sample.setUp()
    try:
        index = make_index(sample)
    finally:
        sample.doCleanups()

    with tempfile.TemporaryDirectory() as temp:
        fixture = Path(temp) / "mixed.bin"
        fixture.write_bytes(index)
        binary = Path(temp) / ("reader.exe" if sys.platform == "win32" else "reader")
        source = Path(__file__).with_name("mod-story.cpp")
        flags = ["-static"] if sys.platform == "win32" else []
        subprocess.run([compiler, "-std=c++17", "-O2", *flags, source, "-o", binary], check=True)
        subprocess.run([binary, fixture], check=True)


if __name__ == "__main__":
    if len(sys.argv) == 3 and sys.argv[1] == "--compiler":
        native(sys.argv[2])
    else:
        unittest.main()
