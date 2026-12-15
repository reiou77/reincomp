"""Check what stays in Python for the Linux download: player preparation.

The launcher's own tests (launcher/linux_test.go) cover the server, the game files and the ports.
"""
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

SCRIPT = Path(__file__).resolve().parents[2] / "build/linux_player/web_launch.py"


class WebLaunchTest(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.game = Path(folder.name)
        self.runtime = self.game / ".reincomp/runtime"
        (self.runtime / "tools").mkdir(parents=True)
        self.script = self.runtime / "tools" / SCRIPT.name
        shutil.copyfile(SCRIPT, self.script)

    def test_a_prepared_player_is_kept(self):
        player = self.game / ".reincomp/player-runtime"
        player.mkdir()
        (player / "marker").touch()
        subprocess.run([sys.executable, "-I", "-X", "utf8", self.script, "prepare-player", self.game], check=True, timeout=10)
        self.assertTrue((player / "marker").exists())

    def test_preparation_reports_a_missing_apk(self):
        (self.runtime / "tools/package_assets.py").write_text(
            "def stage(apk, work, metadata, linux, japanese):\n    raise ValueError('unused')\n")
        result = subprocess.run([sys.executable, "-I", "-X", "utf8", self.script, "prepare-player", self.game],
                                capture_output=True, text=True, timeout=10)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("global-metadata.dat", result.stderr)
        self.assertEqual([p.name for p in (self.game / ".reincomp").iterdir()], ["runtime"])

    def test_jp_uses_a_separate_player_and_unity_preferences(self):
        old = self.game / ".reincomp/player-runtime"
        old.mkdir()
        (old / "marker").write_bytes(b"global")
        jp = self.game / ".reincomp-jp"
        jp.mkdir()
        (self.game / "global-metadata.dat").write_bytes(b"jp")
        (self.runtime / "tools/package_assets.py").write_text(
            "def stage(apk, work, metadata, *, linux, japanese):\n"
            "    assert linux and japanese and metadata == b'jp'\n"
            "    assert work.parent.name == '.reincomp-jp'\n"
            "    raise ValueError('tested JP conversion')\n")
        result = subprocess.run([sys.executable, "-I", "-X", "utf8", self.script, "prepare-player", self.game, jp.name],
                                capture_output=True, text=True, timeout=10)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("tested JP conversion", result.stderr)
        self.assertEqual((old / "marker").read_bytes(), b"global")
        self.assertEqual(list(jp.iterdir()), [])
        (jp / "player-runtime").mkdir()
        subprocess.run([sys.executable, "-I", "-X", "utf8", self.script, "prepare-player", self.game, jp.name],
                       check=True, timeout=10)

    def test_rejects_other_player_state_paths(self):
        result = subprocess.run([sys.executable, "-I", "-X", "utf8", self.script, "prepare-player", self.game, "../.reincomp"],
                                capture_output=True, text=True, timeout=10)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("Unexpected player state folder", result.stderr)


if __name__ == "__main__":
    unittest.main()
