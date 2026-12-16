"""Standalone hosts can opt into server gameplay without running a player."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
import zipfile

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "build"))
import mod_examples
import mod_server
from mod_fixtures import grant


class Standalone(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.folder = Path(tmp.name)

    def pack(self, spec, name="pack", root="mod.json", extra=False):
        path = self.folder / (name + ".zip")
        with zipfile.ZipFile(path, "w", compression=zipfile.ZIP_DEFLATED) as out:
            out.writestr(root, spec if isinstance(spec, bytes) else json.dumps(spec))
            if extra:
                out.writestr("assets/file.png", b"")
        return path

    def compile(self, *files, **options):
        return json.loads(mod_server.compile_packs(files, options))

    def test_every_control(self):
        controls = mod_examples.effects.LABELS
        self.assertEqual(len(controls), 27)
        self.assertEqual(len(mod_server.SUPPORTED), 12)
        for key in controls:
            with self.subTest(key=key):
                path = self.pack(mod_examples.example(key))
                if key in mod_server.SUPPORTED:
                    value = 2 if key.endswith("Multiplier") else True
                    self.assertEqual(self.compile(path)["settings"], {key: value})
                else:
                    with self.assertRaisesRegex(ValueError, "needs a player"):
                        self.compile(path)

    def test_load_order_and_ownership(self):
        a, b = mod_examples.example("expMultiplier"), mod_examples.example("freeSkips")
        b["requires"] = [a["id"]]
        left, right = self.pack(a, "first"), self.pack(b, "second")
        self.assertEqual(self.compile(left, right)["settings"], {"expMultiplier": 2, "freeSkips": True})
        with self.assertRaisesRegex(ValueError, "Load"):
            self.compile(right, left)
        with self.assertRaisesRegex(ValueError, "Duplicate"):
            self.compile(left, left)
        with self.assertRaisesRegex(ValueError, "both control"):
            self.compile(left, self.pack(dict(a, id="also-exp")))
        with self.assertRaisesRegex(ValueError, "conflicts"):
            self.compile(self.pack(dict(a, conflicts=[b["id"]])), right)
        with self.assertRaisesRegex(ValueError, "conflicts"):
            self.compile(left, self.pack(dict(b, conflicts=[a["id"]])))

    def test_options_and_rules(self):
        grants = self.pack(grant())
        extra = self.pack(dict(mod_examples.example("freeSkips"), id="bonus", effects={},
                               rules=[{"event": "challenge", "multiplier": 2}]), "bonus")
        result = self.compile(grants, extra, **{"grant": {"amount": 450, "skip": False}})
        self.assertEqual(result, {"challenge": 2, "grants": [{"item": 1002, "to": "gems", "amount": 450}],
                                  "settings": {"freeSkips": False}})
        self.assertFalse(self.compile(grants, **{"grant": {"convert": False}})["grants"])
        for bad in ([], {"missing": {}}, {"grant": 0}, {"grant": {"skp": False}},
                    {"grant": {"skip": 1}}, {"grant": {"amount": 451}}):
            with self.subTest(bad=bad), self.assertRaises(ValueError):
                mod_server.compile_packs([grants], bad)

    def test_reject_invalid_or_partial_packs(self):
        spec = mod_examples.example("freeSkips")
        for bad in (self.pack(spec, "extra", extra=True), self.pack(spec, "nested", root="pack/mod.json"),
                    self.pack(b"{" + b" " * 1048576, "large"), self.pack(b"{}", "blank"),
                    self.pack(dict(spec, effects={"freeSkips": True, "oneHit": True}), "player"),
                    self.pack(dict(spec, camera={"fov": 45}), "mixed"),
                    self.pack(dict(spec, host="invalid"), "unknown")):
            with self.subTest(path=bad.name), self.assertRaises(ValueError):
                self.compile(bad)
        with self.assertRaises(ValueError):
            self.compile()

    def test_cli_preview_publish_replace(self):
        folder = self.folder / "data"
        folder.mkdir()
        saved = folder / "mods.json"
        saved.write_bytes(b'{"freeSkips":false}')
        args = [sys.executable, str(ROOT / "build/mod_server.py"),
                str(self.pack(mod_examples.example("freeSkips")))]
        result = subprocess.check_output(args)
        self.assertEqual(json.loads(result)["settings"], {"freeSkips": True})
        self.assertEqual(list(folder.iterdir()), [saved])
        args += ["--output", str(folder)]
        subprocess.check_output(args)
        file = folder / "external-gameplay.json"
        self.assertEqual(file.read_bytes(), result.strip())
        options = self.folder / "options.json"
        options.write_bytes(b'{"example-free-skips":{"value":false}}')
        args += ["--options", str(options)]
        self.assertNotEqual(subprocess.run(args, capture_output=True).returncode, 0)
        self.assertEqual(file.read_bytes(), result.strip())
        subprocess.check_output([*args, "--replace"])
        self.assertIs(json.loads(file.read_bytes())["settings"]["freeSkips"], False)
        before = file.read_bytes()
        options.write_bytes(b'{"missing":{}}')
        self.assertNotEqual(subprocess.run([*args, "--replace"], capture_output=True).returncode, 0)
        self.assertEqual(file.read_bytes(), before)
        self.assertEqual(saved.read_bytes(), b'{"freeSkips":false}')
        self.assertEqual(set(folder.iterdir()), {file, saved})


if __name__ == "__main__":
    unittest.main()
