"""Exercise the Windows dashboard's actual document-created script in Chromium."""
from pathlib import Path
import unittest


SCRIPT = (Path(__file__).resolve().parents[3] / "host/bunker_navigation.h").read_text(
    encoding="utf-8").split('LR"js(', 1)[1].split(')js"', 1)[0]


class ControllerNavigation(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        try:
            from playwright.sync_api import Error, sync_playwright
        except ImportError:
            raise unittest.SkipTest("requires Playwright")
        driver = sync_playwright().start()
        cls.addClassCleanup(driver.stop)
        for options in ({}, {"channel": "chrome"}):
            try:
                cls.browser = driver.chromium.launch(headless=True, **options)
                cls.addClassCleanup(cls.browser.close)
                return
            except Error:
                pass
        raise unittest.SkipTest("requires Chromium or Chrome")

    def setUp(self):
        self.page = self.browser.new_page()
        self.addCleanup(self.page.close)
        self.page.set_default_timeout(3000)
        self.errors = []
        self.page.on("pageerror", lambda err: self.errors.append(str(err)))
        self.page.add_init_script("window.chrome ??= {}; chrome.webview = new EventTarget();\n" + SCRIPT)

    def tearDown(self):
        self.assertEqual(self.errors, [])

    def load(self, body):
        self.page.route("http://bunker.test/", lambda r: r.fulfill(content_type="text/html", body=body))
        self.page.goto("http://bunker.test/")

    def pad(self, *actions):
        for action in actions:
            self.page.evaluate("""data => chrome.webview.dispatchEvent(
                new MessageEvent('message', {data}))""", "pad-" + action)

    def test_grid_focus_activation_and_pointer_handoff(self):
        self.load("""<main style="display:grid;grid-template-columns:120px 120px">
            <button id=a>First</button><button hidden>Hidden</button><button id=b>Second</button>
            <button disabled>Disabled</button><a id=c href="#done">Link</a>
            <button aria-disabled="true">Unavailable</button></main>""")
        self.pad("down", "right", "down")
        self.assertEqual(self.page.locator("[data-reincomp-focus]:focus").get_attribute("id"), "c")
        self.pad("activate")
        self.assertTrue(self.page.url.endswith("#done"))
        self.pad("up", "left")
        self.assertEqual(self.page.locator("[data-reincomp-focus]").get_attribute("id"), "a")
        self.pad("pointer")
        self.assertEqual(self.page.locator("[data-reincomp-focus]").count(), 0)
        self.pad("down")
        self.page.click("#b")
        self.assertEqual(self.page.locator("[data-reincomp-focus]").count(), 0)

    def test_settings_scroll_and_stale_selection(self):
        self.load("""<style>input,select,button{display:block;width:120px}</style>
            <select onchange="document.title=this.value"><option>A</option>
              <option disabled>B</option><option>C</option></select>
            <input type=range min=0 max=10 value=5>
            <button style="margin-top:1400px" onclick="this.remove()">Remove</button>
            <button onclick="document.title='unexpected'">Other</button>""")
        self.pad("down", "right")
        self.assertEqual(self.page.title(), "C")
        self.pad("left", "down", "right", "right")
        self.assertEqual(self.page.title(), "A")
        self.assertEqual(self.page.input_value("input"), "7")
        self.pad("down")
        self.assertGreater(self.page.evaluate("scrollY"), 0)
        self.pad("activate", "activate")
        self.assertEqual(self.page.title(), "A")

    def test_sandbox_and_modal_priority(self):
        self.load("""<iframe id="overview" sandbox="allow-scripts" srcdoc="
            <button data-go=programs>Programs</button>
            <button id=options onclick=&quot;parent.postMessage('open','*')&quot;>Options</button>"></iframe>
            <dialog><button id=first>First</button><button id=second>Second</button></dialog>
            <script>onmessage=e=>{if(e.data==='open') document.querySelector('dialog').showModal()}</script>""")
        frame = self.page.frame_locator("#overview")
        self.pad("down", "right")
        frame.locator("#options[data-reincomp-focus]").wait_for()
        self.pad("activate")
        self.page.locator("dialog[open]").wait_for()
        self.pad("down", "right")
        self.assertEqual(self.page.locator("[data-reincomp-focus]").get_attribute("id"), "second")
        self.pad("back")
        self.page.locator("dialog").wait_for(state="hidden")
        self.pad("left")
        frame.locator("[data-go=programs][data-reincomp-focus]").wait_for()

    def test_back_uses_page_return_control(self):
        self.load('<a class="v-return" href="#programs">Programs</a><a href="/bunker/close">Close</a>')
        self.pad("back")
        self.assertTrue(self.page.url.endswith("#programs"))


if __name__ == "__main__":
    unittest.main()
