"""Check the desktop link verifier against a prepared Bunker checkout."""
import os
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
import native_release  # noqa: E402


class ResourceImport(unittest.TestCase):
    def test_patches_add_the_same_verifier(self):
        def additions(name):
            patch = native_release.NATIVE / name
            # The release patch also replaces the final brace with itself.
            return [line for line in patch.read_text(encoding="utf-8").splitlines()
                    if line.startswith("+") and line != "+}"]

        self.assertEqual(additions("windows-resource-import.patch"), additions("windows-resource-import-textures.patch"))

    @unittest.skipUnless(os.environ.get("BUNKER_CHECKOUT"), "set BUNKER_CHECKOUT to a prepared checkout")
    def test_checked_import_keeps_the_original_guard(self):
        mobile = Path(os.environ["BUNKER_CHECKOUT"]) / "server/mobile"
        archive = mobile / "archive.go"
        before = archive.read_bytes()
        with tempfile.TemporaryDirectory() as tmp:
            patched = native_release.checked_archive_import(archive, Path(tmp)).read_text(encoding="utf-8")
        self.assertEqual(archive.read_bytes(), before)
        self.assertEqual(patched.count("func ImportLinkChecked("), 1)
        self.assertIn("return ImportLinkChecked(link, stage, freeBytes, nil)", patched)
        checked = patched.split("func ImportLinkChecked(", 1)[1].split("\n}", 1)[0]
        self.assertIn("checked: checked", checked)
        if (mobile / "packs_import.go").is_file():
            self.assertLess(checked.index("importRunning.Store(true)"), checked.index("defer importRunning.Store(false)"))
            self.assertLess(checked.index("defer importRunning.Store(false)"), checked.index("extractArchive("))
        else:
            self.assertNotIn("importRunning.", checked)
