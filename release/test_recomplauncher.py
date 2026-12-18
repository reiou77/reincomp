"""Easy Setup regression tests for both editions, without game files."""
from contextlib import redirect_stdout
import io
import json
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "build"))
from game_regions import PROFILES
from recomplauncher import package, prepare

PLATFORMS = ("windows", "linux")
EDITIONS = (("global", "jp"), ("jp", "global"))


class EasySetup(unittest.TestCase):
    def test_remembered_inputs_and_commands(self):
        for platform in PLATFORMS:
            for region, other in EDITIONS:
                with self.subTest(platform=platform, region=region):
                    game = PROFILES[region]
                    profile = package.launcher_profile(platform, region)
                    setup = profile["prepare"]
                    self.assertIn(game["label"], profile["name"])
                    self.assertIn(game["label"], setup["label"])
                    apk, master, resources = profile["inputs"]
                    self.assertEqual(apk["role"], "game")
                    self.assertIn(game["masterName"], master["label"])
                    for field, kind in ((apk, "apk"), (master, "master")):
                        self.assertIn(game["label"], field["label"])
                        dump, = field["dumps"]
                        self.assertEqual(dump["size"], game[kind + "Size"])
                        self.assertEqual(dump["crc32"], game[kind + "CRC32"])

                    # The launcher keys remembered selections by ID, including pre-fix selections.
                    ids = [apk["id"], master["id"], resources["id"]]
                    previous = package.launcher_profile(platform, other)
                    saved = {"game", "master", *(item["id"] for item in previous["inputs"])}
                    self.assertEqual(saved.intersection(ids), {"resources"})
                    self.assertEqual(len(set(ids)), 3)
                    self.assertEqual(setup["args"][-3:], ["{input:" + key + "}" for key in ids])
                    self.assertEqual(setup["done"][0], "{data}/ready-jp" if region == "jp" else "{data}/ready")
                    self.assertTrue(setup["done"][-1].endswith("/" + prepare.MASTER))
                    if platform == "linux":
                        state = "{data}/jp/.reincomp-jp/" if region == "jp" else "{data}/.reincomp/"
                        self.assertTrue(all(path.startswith(state) for path in setup["done"][1:] + profile["saves"]))
                        self.assertEqual(setup["program"], [f"runtime/{package.VERSION}/python/bin/python3"])
                    else:
                        self.assertEqual(setup["program"], ["pods/python/python.exe"])
                        self.assertEqual(profile["start"]["program"], ["launcher.exe"])

    def test_region_validation(self):
        for platform in PLATFORMS:
            for region, other in EDITIONS:
                game, alt = PROFILES[region], PROFILES[other]
                recipe = package.setup_recipe(platform, region, dict(game, metadata={}))
                with self.subTest(platform=platform, region=region):
                    with patch.object(prepare, "digest", side_effect=[game["apkSHA256"], game["masterSHA256"]]):
                        self.assertEqual(prepare.check_inputs(recipe, "apk", "master"), game["masterName"])

                    def rejected(apk_hash, master_hash):
                        with patch.object(prepare, "digest", side_effect=[apk_hash, master_hash]):
                            with self.assertRaises(ValueError) as error:
                                prepare.check_inputs(recipe, "apk", "master")
                        self.assertIn(game["label"], str(error.exception))
                        return str(error.exception)

                    message = rejected(alt["apkSHA256"], alt["masterSHA256"])
                    self.assertIn("Both files are " + alt["label"], message)
                    suffix = "windows-x64.zip" if platform == "windows" else "linux-x64.tar.gz"
                    prefix = "reincomp-jp" if other == "jp" else "reincomp"
                    self.assertIn(f"{prefix}-{package.VERSION}-{suffix}", message)
                    self.assertIn("The APK is " + alt["label"], rejected(alt["apkSHA256"], game["masterSHA256"]))
                    message = rejected(game["apkSHA256"], alt["masterSHA256"])
                    self.assertIn("master data is " + alt["label"], message)
                    self.assertIn(game["masterName"], message)
                    for message in (rejected("bad", game["masterSHA256"]), rejected(game["apkSHA256"], "bad")):
                        self.assertNotIn(alt["label"], message)
                        self.assertNotIn("Add a build", message)

    def test_wrong_region_rejected_before_import_or_reusing_ready_state(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            recipe = package.setup_recipe("windows", "jp", dict(PROFILES["jp"], metadata={}))
            (root / "recipe.json").write_text(json.dumps(recipe))
            (root / "ready-jp").write_text("existing installation")
            hashes = [PROFILES["global"][kind + "SHA256"] for kind in ("apk", "master")]
            with (patch.object(prepare, "SETUP", root), patch.object(prepare, "DATA", root),
                  patch.object(prepare, "digest", side_effect=hashes), redirect_stdout(io.StringIO()),
                  self.assertRaisesRegex(ValueError, "Both files are Global")):
                prepare.prepare("game.apk", "master", root / "missing.7z")
            self.assertEqual((root / "ready-jp").read_text(), "existing installation")


if __name__ == "__main__":
    unittest.main()
