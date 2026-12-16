"""Offline authoring tools, texture validation, poses and pack resolution."""
import json
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest
import zipfile
import zlib

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "build"))
import mod_mesh, mod_pack
import external_mods
from external_mods import stories
from external_mods.manifest import PLATFORMS

OBJ = """\
mtllib ignored.mtl
v -1 0 -1
v -1 0 1
v 1 0 1
v 1 0 -1
vt 0 0
vt 0 1
vt 1 1
vt 1 0
usemtl sail
f -4/1 -3/2 -2/3 -1/4
usemtl wood
f 1//1 2//1 3//1
"""
MTL = """\
newmtl sail
Kd 0.5 1 0.75
map_Kd sail.png
newmtl wood
Kd 0.25 0.125 0
"""


def png(width=2, height=2):
    # Four distinct RGBA test texels with a transparent cutout.
    def chunk(key, data):
        return (struct.pack(">I", len(data)) + key + data +
                struct.pack(">I", zlib.crc32(key + data)))

    rows = bytes([0, 0, 255, 0, 255, 0, 0, 255, 255, 0, 255, 0, 0, 255, 255, 255, 255, 0])
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)) +
            chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))


class ModelKit(unittest.TestCase):
    def setUp(self):
        self.root = Path(self.enterContext(tempfile.TemporaryDirectory()))
        self.source = self.root / "model.obj"
        self.source.write_text(OBJ)
        self.mtl = self.root / "colors.mtl"
        self.mtl.write_text(MTL)
        self.folder = self.root / "pack"
        self.folder.mkdir()
        (self.folder / "sail.png").write_bytes(png())
        self.parts = mod_mesh.convert(self.source, self.mtl)
        self.raw = dict(api=1, version="1", author="tester", name="Model", id="model-test",
                        menu=[dict(title="Example", scene="start")],
                        scenes=dict(start=dict(text="", level=dict(bounds=[-4, -4, 4, 4], player="ship", spawn=[0, 0]))),
                        campaign=dict(models=dict(ship=self.parts)))
        self.manifest = self.folder / "mod.json"
        self.manifest.write_text(json.dumps(self.raw))

    def test_mesh(self):
        sail, wood = self.parts
        self.assertEqual(sail["color"], "#80ffbf")
        self.assertEqual(sail["texture"], "sail.png")
        self.assertEqual(len(sail["uv"]), 4)
        self.assertEqual(len(sail["faces"]), 2)
        self.assertEqual(wood["color"], "#402000")
        self.assertNotIn("texture", wood)
        self.assertEqual(mod_mesh.convert(self.source, scale=2, up="z")[0]["vertices"][0], (2, -2, 0))
        self.source.write_text(OBJ.partition("usemtl")[0] + "f 1/1 2/2 3/3\nf 1/2 3/3 4/4\n")
        parts = mod_mesh.convert(self.source, texture="sail.png")
        self.assertEqual(len(parts[0]["vertices"]), 5)  # one split UV seam
        self.assertEqual(len(parts[0]["faces"]), 2)

    def test_nonconvex(self):
        shape = [(0, 0, 0), (0, 0, 1), (.5, 0, .4), (1, 0, 1), (1, 0, 0)]
        for poly in (shape, shape[::-1]):
            faces = list(mod_mesh.triangles(poly, "test"))
            self.assertEqual(len(faces), 3)
            area = 0
            for tri in faces:
                (a, _, b), (c, _, d), (e, _, f) = (poly[i] for i in tri)
                area += abs((c - a) * (f - b) - (d - b) * (e - a)) / 2
            self.assertAlmostEqual(area, .7)

    def test_one_pack(self):
        out = self.root / "Model.zip"
        self.assertEqual(len(mod_pack.build(self.folder, out)), 4)
        with zipfile.ZipFile(out) as z:
            self.assertEqual(set(z.namelist()), {"mod.json", "sail.png"})
        encoded = []
        for platform in PLATFORMS:
            mod, _, assets = external_mods.read_pack(self.folder, platform=platform)
            record = mod.resolve(mod.settings({}), platform)
            data = stories.encode([dict(record, assets=assets)])
            self.assertTrue(data.startswith(b"RCS5") and assets["sail.png"].encode() in data)
            encoded.append(data)
        self.assertEqual(len(set(encoded)), 1)
        before = out.read_bytes()
        for broken in [b"invalid", png(0, 1), png(1025, 1)]:
            (self.folder / "sail.png").write_bytes(broken)
            with self.assertRaises(ValueError):
                mod_pack.build(self.folder, out)
            self.assertEqual(out.read_bytes(), before)

    def test_cli_atomic(self):
        command = [sys.executable, "-B", ROOT / "build/mod_mesh.py", self.source, "-m", self.mtl,
                   "--manifest", self.manifest, "--model", "ship", "--scale", "2", "-o", self.manifest]
        subprocess.run(command, check=True, capture_output=True)
        data = self.manifest.read_bytes()
        part = json.loads(data)["campaign"]["models"]["ship"][0]
        self.assertEqual(part["vertices"][0], [2, 0, -2])
        self.mtl.write_text(MTL.replace("sail.png", "../sail.png"))
        result = subprocess.run(command, capture_output=True)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn(b"Invalid asset filename", result.stderr)
        self.assertEqual(self.manifest.read_bytes(), data)

    def test_reject(self):
        for bad in ["v nan 2 1", "f 1 2 4", "f 1/1 1/2 3/3", "f 1/1 2/2 0/3", "f 1/1 2/2 3/24"]:
            self.source.write_text(OBJ.partition("usemtl")[0] + bad + "\n")
            with self.subTest(bad=bad), self.assertRaises(ValueError):
                mod_mesh.convert(self.source, texture="sail.png")
        for update in [dict(texture="sail.jpeg"), dict(uv=[]), dict(uv=[[200, 2]] * 4), dict(parent="future"),
                       dict(id="self", parent="self"), dict(frames=[dict(phase=0)]),
                       dict(frames=[dict(phase=.1), dict(phase=.2)]),
                       dict(frames=[dict(phase=0), dict(phase=0)]),
                       dict(frames=[dict(phase=0), dict(phase=1)]), dict(cycle="idle")]:
            spec = json.loads(self.manifest.read_bytes())
            spec["campaign"]["models"]["ship"][0].update(update)
            with self.subTest(change=update), self.assertRaises(ValueError):
                external_mods.parse(json.dumps(spec))
        self.raw["variants"] = {"android": {"sail.png": "sail-small.jpg"}}
        with self.assertRaises(ValueError):
            external_mods.parse(json.dumps(self.raw))


if __name__ == "__main__":
    unittest.main()
