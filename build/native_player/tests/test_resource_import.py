"""Check the desktop link verifier against a prepared Bunker checkout."""
import os
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
import native_release  # noqa: E402


class ResourceImport(unittest.TestCase):
    def test_link_verifier_reports_only_after_checksum(self):
        patch = (native_release.NATIVE / "windows-resource-import.patch").read_text(encoding="utf-8")
        self.assertEqual(patch.count("+func ImportLinkChecked("), 1)
        self.assertIn("importRunning.Store(true)", patch)
        self.assertLess(patch.index("if checksum.Sum32() != expected"), patch.index("w.checked(rel, written, expected)"))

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
        self.assertLess(checked.index("importRunning.Store(true)"), checked.index("defer importRunning.Store(false)"))
        self.assertLess(checked.index("defer importRunning.Store(false)"), checked.index("extractArchive("))
