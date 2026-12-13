"""Check the Linux-only Archive movie adapter without a game installation."""
from concurrent.futures import ThreadPoolExecutor
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from archive_movie import webm
from bunker_runtime import prepare_archive_movies


class ArchiveMovieTests(unittest.TestCase):
    def setUp(self):
        base = tempfile.TemporaryDirectory()
        self.addCleanup(base.cleanup)
        self.base = Path(base.name)
        self.source = self.base / "sample clip.mp4"
        self.source.write_bytes(b"original")
        self.cache = self.base / "movies"

    def encode(self, command, **options):
        self.assertEqual(command[command.index("-i") + 1], str(self.source))
        self.assertEqual(command[command.index("-protocol_whitelist") + 1], "file")
        self.assertIn("0:a:0?", command)
        Path(command[-1]).write_bytes(b"converted")

    @patch("archive_movie.subprocess.run")
    def test_concurrent_reads_and_reconversion_after_change(self, run):
        run.side_effect = self.encode
        with ThreadPoolExecutor(3) as pool:
            files = list(pool.map(lambda _: webm(self.source, self.cache), range(3)))
        self.assertEqual(run.call_count, 1)
        self.assertEqual(len(set(files)), 1)
        target = files[0]
        self.assertEqual(target.read_bytes(), b"converted")
        os.utime(target, (1, 1))
        self.assertEqual(webm(self.source, self.cache), target)
        self.assertEqual(run.call_count, 2)
        self.assertEqual(self.source.read_bytes(), b"original")

    @patch("archive_movie.subprocess.run")
    def test_missing_encoder_and_partial_output_leave_no_cache(self, run):
        def fail(command, **options):
            self.encode(command, **options)
            raise subprocess.CalledProcessError(1, command)
        for error in (FileNotFoundError(), fail, subprocess.TimeoutExpired("ffmpeg", 600)):
            run.side_effect = error
            with self.assertLogs("archive_movie", level="WARNING"):
                self.assertIsNone(webm(self.source, self.cache))
            self.assertEqual(list(self.cache.iterdir()), [])
            self.assertEqual(self.source.read_bytes(), b"original")

    def test_only_the_movie_player_requests_conversion(self):
        archive = self.base / "archive"
        templates = archive / "templates"
        templates.mkdir(parents=True)
        code = archive / "app.py"
        code.write_text('    def movie_file(name: str):\n        return FileResponse(target, media_type="video/mp4")\n')
        for name, url in (("cinema", "{{ current.url }}"), ("movies", "/media/movie/{{ current.file }}")):
            (templates / (name + ".html")).write_text(f'<video src="{url}"></video><a href="{url}">File</a>')
        prepare_archive_movies(self.base)
        self.assertIn("webm: bool = False", code.read_text())
        self.assertTrue((archive / "linux_movie.py").is_file())
        for page in templates.glob("*.html"):
            html = page.read_text()
            self.assertEqual(html.count("?webm=1"), 1)
            self.assertNotIn("webm", html.split("<a href=")[1])
        with self.assertRaises(ValueError):
            prepare_archive_movies(self.base)


if __name__ == "__main__":
    unittest.main()
