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

    def write_settings(fps, resolution, screen, path, textures, idle, heat, shadows, reflections, bloom, upscale):
        if upscale not in dict(display.UPSCALE):
            raise ValueError("unknown setting")
        path.write_text(f"fps={fps}\nresolution={resolution}\nscreen={screen}\ntextures={textures}\nidle={idle}\nheat={heat}\n"
                        f"shadows={shadows}\nreflections={reflections}\nbloom={bloom}\nupscale={upscale}\n")

    display.parse_settings, display.write_settings = parse_settings, write_settings
    display.redirect = lambda **query: RedirectResponse("/display?" + "&".join(f"{k}={v}" for k, v in query.items()), 303)
    templates = folder/"templates"
    templates.mkdir()
    (templates/"base.html").write_text("{% block content %}{% endblock %}")
    (templates/"desktop-display.html").write_text(PAGE.read_text())
    display.templates = Jinja2Templates(directory=str(templates))
    display.templates.env.globals["t"] = lambda key, default=None, **_: default or key
    text = types.ModuleType("bunker_text")
    text.t = lambda key, **_: key
    return display, text


@unittest.skipIf(FastAPI is None, "needs fastapi, jinja2 and python-multipart")
class RendererPage(unittest.TestCase):
    def page(self, conf=None, software=True, upscalers=True, nvidia=True, dlss=True):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        folder = Path(tmp.name)
        if conf is not None:
            (folder/"display.conf").write_text(conf)
        display, text = stand_in_display(folder)
        if upscalers:
            for name in ("Fsr31.dll", "amd_fidelityfx_loader_vk.dll", "amd_fidelityfx_upscaler_vk.dll",
                         "Fsr31.so", "libffx_backend_vk_x64.so"):
                (folder/name).touch()
            if dlss:
                for name in ("DlssBridge.dll", "nvngx_dlss.dll", "libnvidia-ngx-dlss.so.310.9.16"):
                    (folder/name).touch()
        with mock.patch.dict(sys.modules, {"android_display": display, "bunker_text": text}), \
                mock.patch.object(desktop_display, "__file__", str(folder/"desktop_display.py")), \
                mock.patch.object(desktop_display, "offer_software", lambda *_: software), \
                mock.patch.object(desktop_display, "gpu_ids", lambda: ["VEN_10DE" if nvidia else "VEN_1002"]):
            desktop_display.install(None, "")
        app = FastAPI()
        app.include_router(display.router)
        self.conf = folder/"display.conf"
        return TestClient(app)

    def form(self, **changes):
        return {"fps": "144", "resolution": "default", "textures": "full", "upscale": "dlss", "window_mode": "windowed", **changes}

    def test_keeps_frame_rate_by_default_and_saves_explicit_idle_choice(self):
        client = self.page()
        client.post("/display", data=self.form())
        self.assertIn("idle=off\nheat=off\n", self.conf.read_text())
        client.post("/display", data=self.form(idle="on"))
        self.assertIn("idle=on\nheat=off\n", self.conf.read_text())

    @mock.patch.dict("os.environ", {"SteamDeck": "1", "REINCOMP_DECK": ""})
    def test_deck_defaults_respect_saved_choices(self):
        html = self.page().get("/display").text
        self.assertIn('<option value="max" selected>', html)
        self.assertIn('<option value="720" selected>', html)
        html = self.page("fps=120\nresolution=640\n").get("/display").text
        self.assertIn('<option value="120" selected>', html)
        self.assertIn('<option value="640" selected>', html)

    def test_gpu_is_the_default(self):
        html = self.page().get("/display").text
        self.assertIn('<option value="gpu" selected>GPU</option>', html)
        self.assertIn('<option value="software">Software (slow, for troubleshooting)</option>', html)
        self.assertIn('<div id="software-note" hidden>', html)
        self.assertIn('<div id="upscaler">', html)

    def test_linux_upscalers(self):
        with mock.patch.object(sys, "platform", "linux"):
            client = self.page()
            for choice in ("fsr31", "dlss"):
                response = client.post("/display", data=self.form(upscale=choice, fsr_quality=0, fsr_sharpness=37))
                self.assertIn(f'<option value="{choice}" selected>', response.text)
                self.assertIn("fsr_quality=0\nfsr_sharpness=37\n", self.conf.read_text())
                self.assertNotIn('value="fsr4"', response.text)
                self.assertIn("restart the game", response.text)
            for options in ({"nvidia": False}, {"dlss": False}):
                html = self.page(**options).get("/display").text
                self.assertIn('value="fsr31"', html)
                self.assertNotIn('value="dlss"', html)
            self.assertNotIn('id="upscaler"', self.page(upscalers=False).get("/display").text)
        with mock.patch.object(sys, "platform", "win32"):
            self.assertIn('value="fsr4"', self.page().get("/display").text)

    def test_hdr(self):
        client = self.page(upscalers=False)
        html = client.get("/display").text
        self.assertIn('id="hdr-controls" hidden', html)
        self.assertIn('Scene HDR', html)
        self.assertIn('F9', html)
        self.assertIn('value="160"', html)
        self.assertIn('for="hdr_color">100%</output>', html)
        self.assertIn('for="hdr_hue">0°</output>', html)
        self.assertIn('for="hdr_warmth">0</output>', html)
        self.assertIn('id="hdr-reset"', html)
        form = self.form(upscale="off", hdr="on", hdr_peak=1450, hdr_paper=220, hdr_ui=170, hdr_color=125,
                         hdr_hue=-37, hdr_warmth=12, hdr_contrast=124, hdr_midtones=86)
        self.assertEqual(client.post("/display", data=form, follow_redirects=False).status_code, 303)
        html = client.get("/display").text
        self.assertIn('<div id="hdr-controls">', html)
        self.assertIn('1450 nits', html)
        self.assertIn('for="hdr_color">125%</output>', html)
        self.assertIn('for="hdr_hue">-37°</output>', html)
        self.assertIn('for="hdr_warmth">12</output>', html)
        self.assertIn('for="hdr_contrast">124%</output>', html)
        self.assertIn('for="hdr_midtones">86%</output>', html)
        client.post("/display", data=self.form(upscale="off", renderer="software"))
        self.assertIn('id="hdr-settings" hidden', client.get("/display").text)
        for line in ("hdr=on", "hdr_peak=1450", "hdr_paper=220", "hdr_ui=170", "hdr_color=125",
                     "hdr_hue=-37", "hdr_warmth=12", "hdr_contrast=124", "hdr_midtones=86"):
            self.assertIn(line, self.conf.read_text().splitlines())

    def test_hdr_color_limits_and_older_settings(self):
        client = self.page("hdr=on\nhdr_color=125\nhdr_paper=260\n")
        html = client.get("/display").text
        self.assertIn('for="hdr_color">125%</output>', html)
        self.assertIn('for="hdr_midtones">100%</output>', html)
        for endpoint in (3, 4):
            values = {item[0]: item[endpoint] for item in desktop_display.HDR_COLORS}
            response = client.post("/display", data=self.form(**values), follow_redirects=False)
            self.assertEqual(response.status_code, 303)
            lines = self.conf.read_text().splitlines()
            self.assertIn("hdr_paper=260", lines)
            for key, value in values.items():
                self.assertIn(f"{key}={value}", lines)

    def test_invalid_hdr(self):
        client = self.page("hdr=invalid\nhdr_paper=7\nhdr_peak=99999\nhdr_ui=no\n")
        html = client.get("/display").text
        for level in (400, 160, 140):
            self.assertIn(f"{level} nits", html)
        before = self.conf.read_bytes()
        for bad in ({"hdr": "unknown"}, {"hdr_peak": 0}, {"hdr_paper": 401}, {"hdr_ui": -1},
                    {"hdr_color": -1}, {"hdr_color": 201}, {"hdr_hue": -181}, {"hdr_hue": 181},
                    {"hdr_contrast": 49}, {"hdr_midtones": 151}, {"hdr_warmth": -101}, {"hdr_warmth": 101}):
            client.post("/display", data=self.form(**bad))
            self.assertEqual(self.conf.read_bytes(), before)

    def test_hdr_and_sdr_color_on_both_players(self):
        for platform in ("linux", "win32"):
            with self.subTest(platform=platform), mock.patch.object(desktop_display.sys, "platform", platform):
                client = self.page("hdr=off\n")
                html = client.get("/display").text
                self.assertIn('id="hdr-controls" hidden', html)
                self.assertIn('id="hdr-colors" role="group"', html)
                self.assertIn('for="hdr_color">100%</output>', html)
                for mode in ("on", "off"):
                    form = self.form(hdr=mode, hdr_peak=900, hdr_ui=210, hdr_paper=260, hdr_color=100,
                                     hdr_hue=-17, hdr_warmth=31, hdr_contrast=89, hdr_midtones=105)
                    response = client.post("/display", data=form, follow_redirects=False)
                    self.assertEqual(response.status_code, 303)
                    fields = dict(line.split("=", 1) for line in self.conf.read_text().splitlines())
                    for name, value in form.items():
                        if name.startswith("hdr"):
                            self.assertEqual(fields[name], str(value))
                    self.assertIn('for="hdr_hue">-17°</output>', client.get("/display").text)

    def test_3d_shadows_on_both_players(self):
        for platform in ("linux", "win32"):
            with self.subTest(platform=platform), mock.patch.object(desktop_display.sys, "platform", platform):
                client = self.page("hdr_color=100\n")
                html = client.get("/display").text
                self.assertIn('id="shadow-controls"', html)
                self.assertIn('value="0" selected>Game default</option>', html)
                self.assertIn('for="shadow_strength">100%</output>', html)
                self.assertIn('for="shadow_detail">0%</output>', html)
                response = client.post("/display", data=self.form(
                    upscale="off", renderer="software", shadow_map="2048", shadow_strength=115, shadow_detail=30))
                self.assertIn('value="2048" selected>High (2048)</option>', response.text)
                self.assertIn('for="shadow_strength">115%</output>', response.text)
                self.assertIn('for="shadow_detail">30%</output>', response.text)
                # A save from an older form must preserve the new keys.
                client.post("/display", data=self.form(upscale="off", shadows="off"))
                lines = self.conf.read_text().splitlines()
                self.assertIn("shadows=off", lines)
                for setting in ("shadow_map=2048", "shadow_strength=115", "shadow_detail=30"):
                    self.assertEqual(lines.count(setting), 1)
                self.assertIn("hdr_color=100", lines)
                self.assertIn('id="shadow-cast" hidden', client.get("/display").text)
                client.post("/display", data=self.form(
                    upscale="off", shadow_map="4096", shadow_strength=0, shadow_detail=100))
                self.assertIn("shadow_strength=0", self.conf.read_text().splitlines())

    def test_invalid_shadow_options_do_not_replace_settings(self):
        client = self.page("shadow_map=1025\nshadow_strength=bad\nshadow_detail=-3\n")
        html = client.get("/display").text
        self.assertIn('value="0" selected>Game default</option>', html)
        self.assertIn('for="shadow_strength">100%</output>', html)
        self.assertIn('for="shadow_detail">0%</output>', html)
        before = self.conf.read_bytes()
        for change in ({"shadow_map": "3000"}, {"shadow_strength": -1}, {"shadow_strength": 151},
                       {"shadow_detail": -1}, {"shadow_detail": 101}):
            client.post("/display", data=self.form(**change))
            self.assertEqual(self.conf.read_bytes(), before)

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
        self.assertLess(html.index('id="fsr-sharpness"'), html.index('id="supersample"'))
        self.assertLess(html.index('id="hdr-settings"'), html.index('id="supersample"'))
        row = html.split('for="supersample"', 1)[1].split('</label>', 1)[0]
        self.assertIn('<details class="info">', row)
        self.assertIn('Not recommended', row)
        self.assertIn('4×', row.split('</details>', 1)[0])
        self.assertIn('<option value="off" selected>Off</option>', html)
        self.assertIn('<option value="150">1.5× the window</option>', html)
        self.assertIn('<option value="200">2× the window</option>', html)

    def test_windows_supersampling_is_not_offered_without_the_plugin(self):
        with mock.patch.object(sys, "platform", "win32"):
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
