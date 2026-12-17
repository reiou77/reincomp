"""Validate the stored format independently of an installed Bunker player."""
from pathlib import Path
import sys
from tempfile import TemporaryDirectory
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import desktop_cursor  # noqa: E402


class DesktopCursor(unittest.TestCase):
    pixels = "fffaf0ff" * (96 * 96)

    def test_copy_round_trip_and_legacy_form(self):
        with TemporaryDirectory() as directory:
            path = Path(directory) / "controller.conf"
            self.assertEqual(desktop_cursor.read(path), "system")
            value = f"custom,48,0,95,{self.pixels}"
            line = desktop_cursor.serialize(path, value)
            path.write_text("ring_fade=hidden\nbind.0.141=144\n" + line, encoding="ascii")
            self.assertEqual(desktop_cursor.read(path), value)
            self.assertEqual(desktop_cursor.serialize(path, None), line)
            self.assertEqual(desktop_cursor.serialize(path, "system"), "")

    def test_retired_theme_falls_back_to_system(self):
        with TemporaryDirectory() as directory:
            path = Path(directory) / "controller.conf"
            value = f"themed,32,6,5,{self.pixels}"
            path.write_text(f"pointer={value}\n", encoding="ascii")
            self.assertEqual(desktop_cursor.read(path), "system")
            self.assertEqual(desktop_cursor.serialize(path, None), "")
            with self.assertRaises(ValueError):
                desktop_cursor.validate(value)

    def test_reject_invisible_invalid_and_injected_profiles(self):
        for name in ("unknown,32,0,0", "custom,15,0,0", "custom,97,0,0", "custom,32,96,0", "custom,32,1,-1"):
            with self.assertRaises(ValueError):
                desktop_cursor.validate(name + "," + self.pixels)
        for pixels in ("", self.pixels[:-1], "0" * len(self.pixels), self.pixels + "\nring_fade=off"):
            with self.assertRaises(ValueError):
                desktop_cursor.validate("custom,32,0,0," + pixels)
        with TemporaryDirectory() as directory:
            path = Path(directory) / "controller.conf"
            path.write_text("pointer=custom,32,0,0,1234\n", encoding="ascii")
            self.assertEqual(desktop_cursor.read(path), "system")


if __name__ == "__main__":
    unittest.main()
