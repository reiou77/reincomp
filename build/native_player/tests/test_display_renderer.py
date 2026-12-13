"""Pod Programs > Display's Renderer: GPU or Software (Mesa's llvmpipe), read by launcher/renderer.go."""
from pathlib import Path
import sys
from urllib.parse import unquote
import tempfile
import types
import unittest
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import desktop_display  # noqa: E402

try:
    from fastapi import FastAPI
    from fastapi.responses import RedirectResponse
    from fastapi.templating import Jinja2Templates
    from fastapi.testclient import TestClient
except ImportError:  # the page test needs Pod Programs' packages
    FastAPI = None

PAGE = Path(__file__).resolve().parents[1]/"desktop-display.html"


class OfferSoftware(unittest.TestCase):
    def test_windows_needs_both_dlls(self):
        with tempfile.TemporaryDirectory() as tmp:
            game = Path(tmp)
            self.assertFalse(desktop_display.offer_software(game, linux=False))
            (game/"software").mkdir()
            (game/"software/opengl32.dll").write_bytes(b"mesa")
            self.assertFalse(desktop_display.offer_software(game, linux=False))
            (game/"software/libgallium_wgl.dll").write_bytes(b"mesa")
            self.assertTrue(desktop_display.offer_software(game, linux=False))

    def test_linux_uses_the_system_mesa(self):
        with tempfile.TemporaryDirectory() as tmp:
            self.assertTrue(desktop_display.offer_software(Path(tmp), linux=True))


def stand_in_display(folder):
    """The parts of Bunker's android_display and bunker_text that the desktop page uses."""
    display = types.ModuleType("android_display")
    display.DEFAULTS = {"fps": "30", "resolution": "default", "textures": "full", "idle": "on", "shadows": "on",
                        "reflections": "on", "bloom": "on", "upscale": "off"}
    display.TEXTURES = [("full", "Full")]
    display.IDLE = [("on", "On"), ("off", "Off")]
    display.EFFECT = [("on", "On"), ("off", "Off")]
    display.conf_path = lambda: folder/"display.conf"

    def parse_settings(lines):
        settings = dict(display.DEFAULTS)
        for line in lines:
            key, _, value = line.partition("=")
            if key.strip() in settings:
                settings[key.strip()] = value.strip()
        return settings

    def write_settings(fps, resolution, screen, path, textures, idle, shadows, reflections, bloom, upscale):
        if upscale not in dict(display.UPSCALE):
            raise ValueError("unknown setting")
        path.write_text(f"fps={fps}\nresolution={resolution}\nscreen={screen}\ntextures={textures}\nidle={idle}\n"
                        f"shadows={shadows}\nreflections={reflections}\nbloom={bloom}\nupscale={upscale}\n")

    display.parse_settings, display.write_settings = parse_settings, write_settings
    display.redirect = lambda **query: RedirectResponse("/display?" + "&".join(f"{k}={v}" for k, v in query.items()), 303)
    templates = folder/"templates"
    templates.mkdir()
    (templates/"base.html").write_text("{% block content %}{% endblock %}")
    (templates/"desktop-display.html").write_text(PAGE.read_text())
    display.templates = Jinja2Templates(directory=str(templates))
    display.templates.env.globals["t"] = lambda key, **_: key
    text = types.ModuleType("bunker_text")
    text.t = lambda key, **_: key
    return display, text


@unittest.skipIf(FastAPI is None, "needs fastapi, jinja2 and python-multipart")
class RendererPage(unittest.TestCase):
    def page(self, conf=None, software=True, upscalers=True):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        folder = Path(tmp.name)
        if conf is not None:
            (folder/"display.conf").write_text(conf)
        display, text = stand_in_display(folder)
        present = mock.patch.object(Path, "is_file", lambda path: upscalers)
        with mock.patch.dict(sys.modules, {"android_display": display, "bunker_text": text}), present, \
                mock.patch.object(desktop_display, "offer_software", lambda *_: software), \
                mock.patch.object(desktop_display, "gpu_ids", lambda: None):
            desktop_display.install(None, "")
        app = FastAPI()
        app.include_router(display.router)
        self.conf = folder/"display.conf"
        return TestClient(app)

    def form(self, **changes):
        return {"fps": "144", "resolution": "default", "textures": "full", "upscale": "dlss", "window_mode": "windowed", **changes}

    def test_gpu_is_the_default(self):
        html = self.page().get("/display").text
        self.assertIn('<option value="gpu" selected>GPU</option>', html)
        self.assertIn('<option value="software">Software (slow, for troubleshooting)</option>', html)
        self.assertIn('<div id="software-note" hidden>', html)
        self.assertIn('<div id="upscaler">', html)

    def test_software_hides_the_upscalers_and_says_why(self):
        html = self.page("upscale=dlss\nrenderer=software\n").get("/display").text
        self.assertIn('<option value="software" selected>', html)
        self.assertIn('<div id="software-note">', html)
        self.assertIn('<div id="upscaler" hidden>', html)
        self.assertIn("Software rendering runs on the CPU: expect about 10–25 FPS at 540p", html)
        self.assertIn("FSR and DLSS are unavailable.", html)
        self.assertNotIn('id="software-reason"', html)

    def test_after_a_start_crash(self):
        html = self.page("renderer=software\nrenderer_reason=start-crash\n").get("/display").text
        self.assertIn('id="software-reason"', html)
        self.assertIn("closed while it was starting on the GPU", html)

    def test_not_offered_without_mesa(self):
        html = self.page("renderer=software\n", software=False).get("/display").text
        self.assertNotIn('id="renderer"', html)
        self.assertIn('<div id="upscaler">', html)

    def test_save(self):
        client = self.page("renderer=gpu\nupscale=dlss\n")
        response = client.post("/display", data=self.form(renderer="software"), follow_redirects=False)
        self.assertEqual(response.status_code, 303)
        self.assertIn("renderer changes the next time the game starts", unquote(response.headers["location"]))
        conf = self.conf.read_text()
        # The upscaler choice stays for a return to GPU; the launcher leaves it off while Software is chosen.
        self.assertIn("renderer=software\n", conf)
        self.assertIn("upscale=dlss\n", conf)

    def test_save_drops_the_crash_reason(self):
        client = self.page("renderer=software\nrenderer_reason=start-crash\n")
        client.post("/display", data=self.form(renderer="gpu"), follow_redirects=False)
        conf = self.conf.read_text()
        self.assertIn("renderer=gpu\n", conf)
        self.assertNotIn("renderer_reason", conf)

    def test_a_form_without_the_renderer_keeps_it(self):
        client = self.page("renderer=software\n")
        client.post("/display", data=self.form(), follow_redirects=False)
        self.assertIn("renderer=software\n", self.conf.read_text())

    def test_unknown_renderer(self):
        client = self.page("renderer=gpu\n")
        response = client.post("/display", data=self.form(renderer="vulkan"), follow_redirects=False)
        self.assertIn("error=Choose a valid renderer.", unquote(response.headers["location"]))
        self.assertEqual(self.conf.read_text(), "renderer=gpu\n")

    def test_software_without_mesa_is_refused(self):
        client = self.page("renderer=gpu\n", software=False)
        response = client.post("/display", data=self.form(renderer="software"), follow_redirects=False)
        self.assertIn("error=", unquote(response.headers["location"]))

    # Supersampling: the scene drawn larger than the window and shrunk, by the plugin with no upscaler.
    def test_supersampling_is_offered_with_the_plugin_and_off_by_default(self):
        html = self.page().get("/display").text
        self.assertIn('<select id="supersample" name="supersample">', html)
        self.assertIn('<option value="off" selected>Off</option>', html)
        self.assertIn('<option value="150">1.5× the window</option>', html)
        self.assertIn('<option value="200">2× the window</option>', html)

    def test_supersampling_is_not_offered_without_the_plugin(self):
        self.assertNotIn('name="supersample"', self.page(upscalers=False).get("/display").text)

    def test_supersampling_is_offered_on_linux_where_the_player_itself_does_it(self):
        with mock.patch.object(sys, "platform", "linux"):
            client = self.page("renderer=gpu\n", upscalers=False)
        self.assertIn('<select id="supersample" name="supersample">', client.get("/display").text)
        client.post("/display", data=self.form(upscale="off", supersample="150"), follow_redirects=False)
        self.assertIn("supersample=150\n", self.conf.read_text())

    def test_supersampling_is_saved_and_read_back(self):
        client = self.page("renderer=gpu\n")
        client.post("/display", data=self.form(upscale="off", supersample="200"), follow_redirects=False)
        self.assertIn("supersample=200\n", self.conf.read_text())
        self.assertIn('<option value="200" selected>2× the window</option>', client.get("/display").text)

    def test_a_form_without_supersampling_keeps_it(self):
        client = self.page("supersample=150\n")
        client.post("/display", data=self.form(), follow_redirects=False)
        self.assertIn("supersample=150\n", self.conf.read_text())

    def test_unknown_supersampling_is_refused(self):
        client = self.page("renderer=gpu\n")
        response = client.post("/display", data=self.form(supersample="400"), follow_redirects=False)
        self.assertIn("error=Choose a valid supersampling.", unquote(response.headers["location"]))
        self.assertEqual(self.conf.read_text(), "renderer=gpu\n")


if __name__ == "__main__":
    unittest.main()
