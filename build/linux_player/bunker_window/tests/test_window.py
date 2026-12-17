#!/usr/bin/env python3
"""Drives bunker-window as the launcher and the game library do, and checks what it answers and shows.

    test_window.py <runtime folder> <fake_game program> <output folder> [--renderer]

Needs Xvfb, openbox, xdotool, xwininfo and ImageMagick. tests/run.sh runs it in Docker.
The launcher, Pod Programs and the game's asset server are small HTTP servers here; the
game is tests/fake_game.c. Their pages take what to do next from the test (fetch "next"),
so that links are followed the way a page follows them.
"""
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import io
import json
import os
from pathlib import Path
import queue
import re
import shutil
import signal
import socket
import struct
import subprocess
import sys
import threading
import time
import wave

RUNTIME, FAKE_GAME, OUT = Path(sys.argv[1]), Path(sys.argv[2]), Path(sys.argv[3])
WORK = Path("/tmp/bunker-window-test")
TOKEN = "s3cret-token"
LAUNCHER, GAME_PAGE, PODS, NOTICE, GAME = "#204060", "#602040", "#206040", "#806020", "#203060"
NOTE = "#1b1a17"  # the pane's own notices
checks = []


def check(name, ok, detail=""):
    checks.append((name, bool(ok), detail))
    print(("ok   " if ok else "FAIL ") + name + (f"  [{detail}]" if detail and not ok else ""), flush=True)


def wait(condition, seconds=20, step=0.1):
    end = time.time() + seconds
    while time.time() < end:
        value = condition()
        if value:
            return value
        time.sleep(step)
    return condition()


POLL = """<script>
async function next() {
  try {
    const t = await (await fetch('%s')).text();
    if (t.startsWith('click:')) document.querySelector(t.slice(6)).click();
    else if (t.startsWith('js:')) setTimeout(t.slice(3), 0);
    else if (t) location.href = t;
  } catch (e) {}
  setTimeout(next, 150);
}
next();
</script>"""


class Site:
    """One loopback server. Pages ask it what to do next; requests are kept for the checks."""

    def __init__(self, respond):
        self.requests, self.actions = [], queue.Queue()
        site = self

        class Handler(BaseHTTPRequestHandler):
            def log_message(self, *args):
                pass

            def do_GET(self):
                path = self.path
                if path.split("?")[0].endswith("/next"):
                    try:
                        body = site.actions.get_nowait()
                    except queue.Empty:
                        body = ""
                    status, kind, extra = 200, "text/plain", {}
                else:
                    site.requests.append((path, dict(self.headers)))
                    status, kind, body, extra = respond(site, path, self.headers)
                data = body.encode() if isinstance(body, str) else body
                self.send_response(status)
                self.send_header("Content-Type", kind)
                self.send_header("Content-Length", str(len(data)))
                self.send_header("Cache-Control", "no-store")
                for name, value in extra.items():
                    self.send_header(name, value)
                self.end_headers()
                self.wfile.write(data)

        self.server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        self.port = self.server.server_address[1]
        self.url = f"http://127.0.0.1:{self.port}"
        threading.Thread(target=self.server.serve_forever, daemon=True).start()

    def do(self, action):
        self.actions.put(action)

    def saw(self, pattern, header=None):
        for path, headers in list(self.requests):
            if re.search(pattern, path) and (header is None or header(headers)):
                return True
        return False


CLICKS = "<script>addEventListener('click', e => fetch('clicked?x=' + e.clientX + '&y=' + e.clientY))</script>"


def page(colour, text, poll, more=""):
    return (f"<!doctype html><meta charset=utf-8><title>{text}</title><body style='margin:0;background:{colour};color:#fff;"
            f"font:20px sans-serif'>{CLICKS}<p>{text}</p>{more}{POLL % poll}")


def launcher_site(site, path, headers):
    if path == "/tok/":
        return 200, "text/html", page(LAUNCHER, "LAUNCHER", "/tok/next",
            "<a id=out href='https://example.invalid/out' style='display:block;position:fixed;left:0;top:200px;width:100vw;height:100px;background:#000'>external</a>"
            "<iframe id=worker hidden></iframe>"), {}
    if path == "/tok/?game":
        tall = "<div style='height:3000px'></div><script>addEventListener('scroll',()=>{if(scrollY>50&&!window.s){window.s=1;fetch('/tok/scrolled')}})</script>"
        return 200, "text/html", page(GAME_PAGE, "IN GAME", "/tok/next", tall), {}
    if path == "/tok/logs.zip":
        return 200, "application/zip", b"PK-test-archive", {"Content-Disposition": 'attachment; filename="logs.zip"'}
    return (200, "text/plain", "", {}) if re.match(r"/tok/(clicked|scrolled|said)", path) else (404, "text/plain", "no", {})


def pods_site(site, path, headers):
    cookies = headers.get("Cookie", "")
    if path.startswith("/report"):
        return 200, "text/plain", "", {}
    if f"lunar_tools={TOKEN}" not in cookies:
        return 403, "text/html", page("#a00000", "FORBIDDEN", "/next"), {}
    if path == "/sample.wav":
        audio = io.BytesIO()
        with wave.open(audio, "wb") as output:
            output.setparams((1, 2, 8000, 0, "NONE", ""))
            output.writeframes(bytes(1600))
        return 200, "audio/wav", audio.getvalue(), {}
    report = "<script>fetch('/report?c='+encodeURIComponent(document.cookie))</script>"
    # Archive character pages load a voice sample and can open a 3D viewer.
    # A missing GStreamer element can terminate WebKit even before playback.
    if path == "/users":
        report += """<audio preload="metadata" onloadedmetadata="fetch('/report?audio')" src="/sample.wav"></audio>
          <script>
          const gl = document.createElement('canvas').getContext('webgl2');
          if (gl) gl.clear(gl.COLOR_BUFFER_BIT);
          requestAnimationFrame(()=>requestAnimationFrame(()=>fetch('/report?paint')));
          </script>"""
    return 200, "text/html", page(PODS, "PODS " + path, "/next", report), {}


def asset_site(site, path, headers):
    if path.startswith("/missing"):
        return 404, "text/html", "<body style='background:#000'>gone", {}
    # A text box, as the game's inquiry form has: what is typed in it is sent here.
    box = ("<input id=box style='position:fixed;left:0;top:40px;width:100%;height:40px;font:20px sans-serif' "
           "oninput=\"fetch('/typed?v='+encodeURIComponent(this.value))\">")
    return 200, "text/html", page(NOTICE, "NOTICE " + path, "/next", box), {}


def sh(*command, **options):
    return subprocess.run(command, text=True, stdout=subprocess.PIPE, stderr=subprocess.PIPE, **options).stdout.strip()


def geometry(window):
    info = sh("xwininfo", "-id", str(window))
    def value(label):
        match = re.search(label + r":\s+(-?\d+)", info)
        return int(match[1]) if match else None
    return {"x": value("Absolute upper-left X"), "y": value("Absolute upper-left Y"), "w": value("Width"), "h": value("Height"),
            "mapped": "IsViewable" in info}


def windows(name):
    return [int(w) for w in sh("xdotool", "search", "--name", name).split()]


def shown(name):
    return [int(w) for w in sh("xdotool", "search", "--onlyvisible", "--name", name).split()]


def shot(name):
    path = OUT / f"{name}.png"
    subprocess.run(["import", "-window", "root", str(path)], stderr=subprocess.DEVNULL)
    return path


def pixel(x, y, name="probe"):
    path = shot(name)
    text = sh("convert", str(path), "-format", f"%[hex:p{{{x},{y}}}]", "info:")
    return "#" + text[:6].lower()


def lines_of(stream, sink):
    for line in stream:
        sink.put(line.rstrip("\n"))
    sink.put(None)


class Lines:
    def __init__(self, stream):
        self.queue, self.seen = queue.Queue(), []
        threading.Thread(target=lines_of, args=(stream, self.queue), daemon=True).start()

    def expect(self, pattern, seconds=20):
        """The first line not yet taken that matches. Lines before it stay in `seen`."""
        end = time.time() + seconds
        for i, line in enumerate(self.seen):
            if line is not None and re.search(pattern, line):
                del self.seen[i]
                return line
        while time.time() < end:
            try:
                line = self.queue.get(timeout=0.2)
            except queue.Empty:
                continue
            if line is not None and re.search(pattern, line):
                return line
            self.seen.append(line)
            if line is None:
                break
        return None

    def none(self, pattern, seconds=1.5):
        """No new line matches for a while. Lines read before this do not count."""
        self.seen.clear()
        return self.expect(pattern, seconds) is None


def dialog(title, text, key="ctrl+l", folder=False):
    """Types a path into the file chooser named TITLE and accepts it. None for TEXT presses Escape."""
    found = wait(lambda: shown(title), 20)
    if not found:
        return False
    time.sleep(1.0)
    shot("dialog-" + re.sub(r"\W+", "-", title).lower())
    sh("xdotool", "windowactivate", "--sync", str(found[-1]))
    if text is None:
        sh("xdotool", "key", "Escape")
        return True
    sh("xdotool", "key", key)
    time.sleep(0.4)
    sh("xdotool", "type", "--delay", "15", text)
    time.sleep(0.3)
    sh("xdotool", "key", "Return")
    if folder:
        # Return opens the folder typed; the dialog's own button then chooses it.
        time.sleep(1.0)
        sh("xdotool", "key", "alt+o")
    return True


def renderer():
    """Exercise both the accelerated and 2D paths on the build image's X server."""
    OUT.mkdir(parents=True, exist_ok=True)
    WORK.mkdir(exist_ok=True)
    check("renderer: GLES and its dispatch table both come from the host",
          not any((RUNTIME / "webkit/lib").glob("libGLES*.so*")) and not (RUNTIME / "webkit/lib/libGLdispatch.so.0").exists())

    def probe(site, path, headers):
        if path == "/tok/":
            return 200, "text/html", f"""<body><script>
                const gl = document.createElement('canvas').getContext('webgl2');
                document.body.style.background = gl ? '{LAUNCHER}' : '{PODS}';
                fetch('/tok/said?webgl=' + !!gl);
                </script>""", {}
        return launcher_site(site, path, headers)

    for forced in (False, True):
        site = Site(probe)
        env = dict(os.environ, HOME=str(WORK))
        if forced:
            env["BUNKER_WINDOW_GPU"] = "0"
        else:
            env.pop("BUNKER_WINDOW_GPU", None)
        window = subprocess.Popen([RUNTIME / "bunker-window", WORK, site.url + "/tok/"], env=env,
                                  stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
        out = Lines(window.stdout)
        line = out.expect(r"^window\t\d+$")
        xid = int(line.split("\t")[1])

        def drawn(gl):
            g = geometry(xid)
            colour = LAUNCHER if gl == "true" else PODS
            return site.saw(r"/tok/said\?webgl=" + gl) and pixel(g["x"] + 100, g["y"] + 100, "webgl-" + gl) == colour

        def crash():
            # Only the test launcher's own web child. Leave the network process running.
            pid = int(sh("pgrep", "-P", str(window.pid), "-f", "/WebKitWebProcess "))
            os.kill(pid, signal.SIGKILL)

        if forced:
            check("renderer: BUNKER_WINDOW_GPU=0 starts in 2D", wait(lambda: drawn("false")))
        else:
            check("renderer: Archive WebGL works by default", wait(lambda: drawn("true")))
            crash()
            check("renderer: a web process crash reloads the page in 2D", wait(lambda: drawn("false")))
            crash()
            check("renderer: a second crash goes to native setup instead of looping", out.expect("^setup-state$", 10))
        window.stdin.close()
        check("renderer: clean shutdown", wait(lambda: window.poll() == 0, 10))
    return 1 if any(not ok for _, ok, _ in checks) else 0


def main():
    shutil.rmtree(WORK, ignore_errors=True)
    for folder in ("root", "data", "files/extracted", "bin", "home/Downloads"):
        (WORK / folder).mkdir(parents=True)
    OUT.mkdir(parents=True, exist_ok=True)
    for name in ("dump.zip", "save.zip", "master.bin.e"):
        (WORK / "files" / name).write_bytes(b"x")
    # External links go to the desktop's browser: here, a script that writes down what it was given.
    opener = WORK / "bin" / "xdg-open"
    opener.write_text(f"#!/bin/sh\necho \"$1 LD=$LD_LIBRARY_PATH SHM=$WEBKIT_DMABUF_RENDERER_FORCE_SHM DMA=$WEBKIT_DISABLE_DMABUF_RENDERER\" >> {WORK}/opened\n")
    opener.chmod(0o755)
    # A joystick device the test writes itself: events as <linux/joystick.h> lays them out.
    (WORK / "pads").mkdir()
    os.mkfifo(WORK / "pads" / "js0")
    pad_pipe = os.open(WORK / "pads" / "js0", os.O_RDWR)

    def joystick(kind, number, value):
        os.write(pad_pipe, struct.pack("<IhBB", int(time.time() * 1000) & 0xffffffff, value, kind, number))

    env = dict(os.environ, DISPLAY=":7", HOME=str(WORK / "home"), PATH=f"{WORK}/bin:" + os.environ["PATH"], XDG_RUNTIME_DIR=str(WORK),
               BUNKER_WINDOW_PAD_DIR=str(WORK / "pads"))
    shm = "WEBKIT_DMABUF_RENDERER_FORCE_SHM"
    env.pop(shm, None)
    os.environ.update(env)
    xvfb = subprocess.Popen(["Xvfb", ":7", "-screen", "0", "1280x800x24"], stderr=subprocess.DEVNULL)
    wait(lambda: Path("/tmp/.X11-unix/X7").exists(), 20)
    openbox = subprocess.Popen(["openbox"], stderr=subprocess.DEVNULL)
    time.sleep(2)

    launcher, pods, assets = Site(launcher_site), Site(pods_site), Site(asset_site)
    home = launcher.url + "/tok/"
    state, sock_path, data = WORK / "data/bunker-view.json", WORK / "data/view.sock", WORK / "data"
    log = open(OUT / "bunker-window.log", "w")

    # --- the setup shown without a web view ---
    native = subprocess.Popen([RUNTIME / "bunker-window", WORK / "root", home, "--data", data, "--native-setup"], stdin=subprocess.PIPE,
                              stdout=subprocess.PIPE, stderr=log, text=True, env=dict(env, REINCOMP_LAUNCHER_ASSET_PORT="38123", **{shm: "0"}))
    out = Lines(native.stdout)
    check("native setup: window line", out.expect(r"^window\t\d+$"))
    check("starter: preserves the explicit buffer transport choice",
          f"{shm}=0".encode() in Path(f"/proc/{native.pid}/environ").read_bytes().split(b"\0"))
    check("native setup: asks for its state", out.expect(r"^setup-state$") and out.expect(r"^setup-state$", 5))
    native.stdin.write("setup 3\tGame files are ready.\n")
    native.stdin.flush()
    time.sleep(1.5)
    sh("xdotool", "windowactivate", "--sync", str(shown("Nier Reincarnation")[-1]))
    shot("native-setup")
    # The port's field has the keyboard: the buttons were disabled when the window opened.
    sh("xdotool", "key", "shift+Tab", "shift+Tab", "shift+Tab", "space")
    check("native setup: first button asks for the archive", out.expect(r"^setup-choose$", 5))
    sh("xdotool", "key", "Tab", "Tab", "Tab", "Tab", "space")
    check("native setup: Save ports sends the port", out.expect(r"^setup-save-port\t38123$", 5))
    native.stdin.close()
    check("native setup: ends when the launcher closes its input", wait(lambda: native.poll() == 0, 10), native.poll())

    # --- the launcher's window ---
    window = subprocess.Popen([RUNTIME / "bunker-window", WORK / "root", home, "--data", data, "--state", state, "--socket", sock_path],
                              stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=log, text=True, env=env)
    out = Lines(window.stdout)

    def send(line):
        window.stdin.write(line + "\n")
        window.stdin.flush()

    line = out.expect(r"^window\t\d+$", 60)
    check("launcher: prints its window", line)
    check("launcher: the web view defaults to shared memory",
          f"{shm}=1".encode() in Path(f"/proc/{window.pid}/environ").read_bytes().split(b"\0"))
    main_window = int(line.split("\t")[1])
    check("launcher: loads the launcher's URL", wait(lambda: launcher.saw(r"^/tok/$"), 60))
    wait(lambda: geometry(main_window)["mapped"], 20)
    time.sleep(2)
    g = geometry(main_window)
    check("launcher: 960x520 window named Nier Reincarnation", (g["w"], g["h"]) == (960, 520) and main_window in windows("^Nier Reincarnation$"), g)
    check("launcher: the page is drawn", wait(lambda: pixel(g["x"] + 600, g["y"] + 100, "launcher") == LAUNCHER, 20), pixel(g["x"] + 600, g["y"] + 100))
    sh("xdotool", "mousemove", str(g["x"] + 600), str(g["y"] + 100), "click", "1")
    check("launcher: the first click after it opens reaches the page", wait(lambda: launcher.saw(r"^/tok/clicked\?x=600&y=100$"), 5),
          [p for p, _ in launcher.requests])
    helpers = sh("sh", "-c", "ps -eo args | grep -E 'WebKit(Web|Network)Process' | grep -v grep | cut -c1-90")
    check("launcher: WebKit's programs run from the bundle", "././/lib/x86_64-linux-gnu/webkit2gtk-4.1/WebKitWebProcess" in helpers, helpers)
    web_pid = sh("sh", "-c", "pgrep -f WebKitWebProcess | head -1")
    maps = Path(f"/proc/{web_pid}/maps").read_text() if web_pid else ""
    system = sorted(set(re.findall(r"/usr/lib\S*(?:webkit|javascriptcore|libgtk-3|libglib-2|libicu|libsoup)\S*", maps)))
    check("launcher: the web process loads WebKit, GTK and GLib from the bundle only", str(RUNTIME / "webkit/lib/libwebkit2gtk-4.1.so.0") in maps and not system, system)

    for command, title, typed, answer in (
            ("choose", "Choose the Android resource dump", str(WORK / "files/dump.zip"), "picked\t" + str(WORK / "files/dump.zip")),
            ("import-save", "Import save backup", str(WORK / "files/save.zip"), "import-save\t" + str(WORK / "files/save.zip")),
            ("import-master", "Import master data", str(WORK / "files/master.bin.e"), "import-master\t" + str(WORK / "files/master.bin.e")),
            ("choose-folder", "Choose the extracted Android game files", str(WORK / "files/extracted"), "picked-folder\t" + str(WORK / "files/extracted")),
            ("choose-in-place", "Choose the extracted Android game files", str(WORK / "files/extracted"), "picked-in-place\t" + str(WORK / "files/extracted")),
            ("export-save", "Export save backup", str(WORK / "files/backup"), "export-save\t" + str(WORK / "files/backup.zip")),
            ("choose", "Choose the Android resource dump", None, "cancel")):
        send(command)
        opened = dialog(title, typed, "ctrl+a" if command == "export-save" else "ctrl+l", "extracted" in title)
        got = out.expect(r"^(picked|import|export|cancel)", 15) if opened else None
        check(f"picker: {command} answers {answer!r}", got == answer, got)
        wait(lambda: not shown(title), 5)

    send("program /users")
    check("program: says the Bunker is starting until the state file is there", wait(lambda: pixel(g["x"] + 600, g["y"] + 100, "starting") == NOTE, 15))
    state.write_text(json.dumps({"url": pods.url, "token": TOKEN, "theme": "light"}))
    check("program: opens Pod Programs at the path with the session cookie",
          wait(lambda: pods.saw(r"^/users$", lambda h: f"lunar_tools={TOKEN}" in h.get("Cookie", "") and "lunar_theme=light" in h.get("Cookie", "")), 15), pods.requests)
    check("program: audio metadata loads", wait(lambda: pods.saw(r"^/report\?audio$"), 15))
    check("program: paints after probing WebGL", wait(lambda: pods.saw(r"^/report\?paint$"), 10))
    check("program: Pod Programs is drawn", wait(lambda: pixel(g["x"] + 600, g["y"] + 100, "program") == PODS, 15))
    check("program: the page reads the theme cookie but not the session one",
          wait(lambda: pods.saw(r"^/report\?c=.*lunar_theme"), 10) and not pods.saw(r"^/report\?c=.*lunar_tools"), pods.requests[-3:])
    sh("xdotool", "windowactivate", "--sync", str(main_window))
    sh("xdotool", "key", "ctrl+b")
    check("program: Ctrl+B returns to the launcher's page", wait(lambda: pixel(g["x"] + 600, g["y"] + 100) == LAUNCHER, 10))
    sh("xdotool", "key", "ctrl+b")
    check("program: Ctrl+B again shows Pod Programs", wait(lambda: pixel(g["x"] + 600, g["y"] + 100) == PODS, 10))
    pods.do("/bunker/close")
    check("program: the pages' Close returns to the launcher's page", wait(lambda: pixel(g["x"] + 600, g["y"] + 100) == LAUNCHER, 10))
    state.write_text(json.dumps({"error": "Lunar Tear could not start."}))
    send("program /")
    check("program: an error in the state file is shown", wait(lambda: pixel(g["x"] + 600, g["y"] + 100, "error") == NOTE, 10))
    send("reset-program")
    check("reset-program: back to the launcher's page", wait(lambda: pixel(g["x"] + 600, g["y"] + 100) == LAUNCHER, 10))
    send("program //evil")
    check("program: a path that is not a Pod Programs page is ignored", wait(lambda: pixel(g["x"] + 600, g["y"] + 100) == LAUNCHER, 2))
    # alert(), confirm() and prompt(): a dialog named Bunker, and no window that names the page's address.
    for script, keys, answer in (("confirm('Stop Lunar Tear?')", ["Return"], "true"), ("confirm('Stop Lunar Tear?')", ["Escape"], "false"),
                                 ("prompt('Port', '8080')", ["ctrl+a", "9", "Return"], "9"), ("(alert('Saved.'), 'shown')", ["Return"], "shown")):
        launcher.do(f"js:fetch('said?a=' + {script})")
        asked = wait(lambda: shown("^Bunker$"), 10)
        named = sh("sh", "-c", "xwininfo -root -tree | grep -E '127\\.0\\.0\\.1|/tok/' || true")
        if asked:
            time.sleep(0.5)
            shot("script-dialog")
            sh("xdotool", "windowactivate", "--sync", str(asked[-1]))
            sh("xdotool", "key", *keys)
        check(f"dialog: {script} is asked in a window named Bunker and answers {answer}",
              asked and not named and wait(lambda: launcher.saw(r"^/tok/said\?a=" + answer + "$"), 10), (named, [p for p, _ in launcher.requests if "said" in p]))
        launcher.requests[:] = [r for r in launcher.requests if "said" not in r[0]]
        wait(lambda: not shown("^Bunker$"), 5)
    launcher.do(f"js:document.getElementById('worker').src = '{assets.url}/worker.html'")
    check("launcher: its page loads nothing from another origin, in a frame either", not wait(lambda: assets.saw(r"^/worker.html$"), 3))
    sh("xdotool", "mousemove", str(g["x"] + 300), str(g["y"] + 250), "click", "1")
    opened = wait(lambda: (WORK / "opened").exists() and (WORK / "opened").read_text(), 10) or ""
    check("launcher: an outside link goes to the desktop's browser, without the bundle's libraries",
          opened.startswith("https://example.invalid/out LD=") and "webkit" not in opened, opened)
    check("launcher: desktop browser keeps the host's renderer settings", opened.rstrip().endswith(" SHM= DMA="), opened)
    check("launcher: and the page stays", pixel(g["x"] + 600, g["y"] + 100) == LAUNCHER)
    state.write_text(json.dumps({"url": pods.url, "token": TOKEN, "theme": "dark"}))
    send("borderless")
    send("windowed")

    # --- the game starts ---
    game = subprocess.Popen([FAKE_GAME, "800", "450"], stdout=subprocess.PIPE, text=True, env=env)
    game_out = Lines(game.stdout)
    game_window = int(game_out.expect(r"^window \d+").split()[1])
    wait(lambda: geometry(game_window)["mapped"], 10)
    sh("xdotool", "windowmove", "--sync", str(game_window), "200", "150")
    send(f"player {game.pid}")
    check("player: the launcher's window makes way for the game", wait(lambda: not geometry(main_window)["mapped"], 15))
    size = (data / "window-size").read_text() if (data / "window-size").exists() else ""
    check("player: the window's size is saved as Windows saves it", size == "960 520 0\n", size)
    link = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    link.connect(str(sock_path))
    view = Lines(link.makefile("r", encoding="utf-8"))

    def tell(line):
        link.sendall((line + "\n").encode())

    def over_game(seconds=10):
        def same():
            overlay = shown("^Bunker$")
            if not overlay:
                return None
            a, b = geometry(overlay[-1]), geometry(game_window)
            return overlay[-1] if all(a[k] == b[k] for k in "xywh") else None
        return wait(same, seconds)

    check("socket: says the pane is closed on connect", view.expect(r"^visible 0$", 10))
    tell("screen 1600 900")
    # During play the game reads the controller and says where its ring is, in Unity's screen pixels.
    g0 = geometry(game_window)
    cx, cy = g0["x"] + g0["w"] // 2, g0["y"] + g0["h"] // 2
    tell("ring 800 450 255")
    check("ring: the game's controller ring shows over the game where the game says",
          wait(lambda: pixel(cx + 12, cy, "play-ring") == "#ffffff" and pixel(cx, cy) == GAME, 10), (pixel(cx + 12, cy), pixel(cx, cy)))
    tell("cursor 1 local hidden")
    tell("ring 800 450 255")
    check("ring: hidden also clears a ring already on screen", wait(lambda: pixel(cx + 12, cy) == GAME, 10))
    tell("cursor 2 local auto")
    tell("ring 800 450 255")
    check("ring: switching back restores drawing", wait(lambda: pixel(cx + 12, cy) == "#ffffff", 10))
    tell("ring 0 0 0")
    check("ring: and hides when the game says so", wait(lambda: pixel(cx + 12, cy) == GAME, 10), pixel(cx + 12, cy))
    sh("xdotool", "windowactivate", "--sync", str(game_window))
    tell("toggle")
    check("toggle: visible 1", view.expect(r"^visible 1$", 30))
    overlay = over_game(20)
    gg = geometry(game_window)
    check("toggle: the pane covers the game's client area exactly", overlay, (shown("^Bunker$") and geometry(shown("^Bunker$")[-1]), gg))
    check("toggle: the pane's first page is <launcher>?game", wait(lambda: launcher.saw(r"^/tok/\?game$"), 20))
    check("toggle: it is drawn over the game", wait(lambda: pixel(gg["x"] + 600, gg["y"] + 50, "pane") == GAME_PAGE, 20), pixel(gg["x"] + 600, gg["y"] + 50))
    # -f: the window that has the keyboard, not the window of the screen's it lies in.
    focus = sh("xdotool", "getwindowfocus", "-f")
    check("toggle: the pane has the keyboard", wait(lambda: sh("xdotool", "getwindowfocus", "-f") != str(game_window) and game_out.expect("^focus out$", 5), 5), focus)
    tree = sh("xwininfo", "-children", "-id", str(overlay)) if overlay else ""
    check("toggle: the pane is a window in the game's window, as on Windows", re.search(r"Parent window id: %s\b" % hex(game_window), tree), tree)

    sh("xdotool", "windowmove", str(game_window), "320", "220")
    check("follow: the pane moves with the game", over_game(10), (shown("^Bunker$") and geometry(shown("^Bunker$")[-1]), geometry(game_window)))
    sh("xdotool", "windowsize", str(game_window), "960", "540")
    check("follow: the pane resizes with the game", over_game(10) and geometry(game_window)["w"] == 960, (shown("^Bunker$") and geometry(shown("^Bunker$")[-1]), geometry(game_window)))
    gg = geometry(game_window)
    shot("pane-resized")

    launcher.do("open/users")
    check("open/: Pod Programs opens in the pane with the session cookie",
          wait(lambda: pods.saw(r"^/users$", lambda h: "lunar_theme=dark" in h.get("Cookie", "") and f"lunar_tools={TOKEN}" in h.get("Cookie", "")), 20))
    check("open/: and is drawn", wait(lambda: pixel(gg["x"] + 600, gg["y"] + 50, "pane-pods") == PODS, 15))
    before = sum(1 for path, _ in launcher.requests if path == "/tok/?game")
    pods.do("/bunker/close")
    check("close: Pod Programs' Close returns to the launcher's page, the pane stays",
          wait(lambda: sum(1 for path, _ in launcher.requests if path == "/tok/?game") == before + 1, 15) and view.none(r"^visible", 1))
    wait(lambda: pixel(gg["x"] + 600, gg["y"] + 50) == GAME_PAGE, 10)

    # The controller, read by the window itself while the pane shows. The device is a
    # pipe here, so the test also says what the kernel says when a joystick is opened.
    def pad_opened():
        for number in range(13):
            joystick(0x81, number, 0)

    sh("xdotool", "mousemove", "5", "5")
    pad_opened()
    joystick(2, 3, -32767)
    joystick(2, 4, -32767)
    time.sleep(1.0)
    shot("pad-ring")
    time.sleep(2.0)
    joystick(2, 3, 0)
    joystick(2, 4, 0)
    joystick(1, 0, 1)
    time.sleep(0.3)
    joystick(1, 0, 0)
    check("pad: the right stick takes the cursor to the corner and A clicks there",
          wait(lambda: launcher.saw(r"^/tok/clicked\?x=[0-3]&y=[0-3]$"), 10), [p for p, _ in launcher.requests if "clicked" in p])
    joystick(2, 1, 32767)
    check("pad: the left stick scrolls the page", wait(lambda: launcher.saw(r"^/tok/scrolled$"), 10))
    joystick(2, 1, 0)
    joystick(1, 1, 1)
    check("pad: B closes the pane", view.expect(r"^visible 0$", 10))
    joystick(1, 1, 0)
    joystick(1, 6, 1)
    joystick(1, 6, 0)
    check("pad: nothing is read while the pane is closed", view.none(r"^visible", 2))
    tell("toggle")
    check("pad: the game opens the pane again", view.expect(r"^visible 1$", 10))
    pad_opened()
    time.sleep(0.5)
    joystick(1, 6, 1)
    check("pad: the Bunker button closes the pane", view.expect(r"^visible 0$", 10))
    joystick(1, 6, 0)
    check("hide: the window over the game is gone", wait(lambda: not shown("^Bunker$"), 10))
    game_out.expect("^focus in$", 5)
    time.sleep(0.5)
    sh("xdotool", "key", "x")
    check("hide: the game has the keyboard again", game_out.expect(r"^key x$", 5))

    tell("toggle")
    check("toggle: opens again", view.expect(r"^visible 1$", 10) and over_game(10))
    time.sleep(1.0)
    sh("xdotool", "key", "ctrl+b")
    check("Ctrl+B in the pane closes it", view.expect(r"^visible 0$", 10))
    tell("toggle")
    view.expect(r"^visible 1$", 10)
    wait(lambda: launcher.actions.empty(), 1)
    launcher.do("/bunker/desktop-toggle")
    check("the page's toggle link closes the pane", view.expect(r"^visible 0$", 15))

    tell("toggle")
    view.expect(r"^visible 1$", 10)
    over_game(10)
    sh("xdotool", "windowminimize", str(game_window))
    check("minimise: the pane goes with the game", wait(lambda: not shown("^Bunker$"), 10))
    sh("xdotool", "windowmap", str(game_window))
    sh("xdotool", "windowactivate", str(game_window))
    check("restore: the pane is back over the game", over_game(15))
    launcher.do("logs.zip")
    saved = WORK / "files" / "saved-logs.zip"
    opened = dialog("Save As", str(saved), "ctrl+a")
    check("download: logs.zip is saved where the dialog says", opened and wait(lambda: saved.exists() and saved.read_bytes() == b"PK-test-archive", 15))
    wait(lambda: not shown("Save As"), 5)
    tell("toggle")
    check("toggle: closes", view.expect(r"^visible 0$", 10))

    # --- the game's own pages ---
    gg = geometry(game_window)
    inside, outside = (gg["x"] + gg["w"] // 2, gg["y"] + gg["h"] // 2), (gg["x"] + 20, gg["y"] + 20)
    notice = assets.url + "/notice.html"
    tell("page " + json.dumps({"action": "init", "id": "p1", "x": 400, "y": 225, "w": 800, "h": 450}))
    tell("page " + json.dumps({"action": "header", "id": "p1", "text": "X-Reincomp-Test", "extra": "yes"}))
    tell("page " + json.dumps({"action": "load", "id": "p1", "text": notice}))
    check("page: PageStarted", view.expect(r"^event p1@PageStarted@" + re.escape(notice) + "$", 30))
    line = view.expect(r"^event p1@PageFinished@", 30)
    check("page: PageFinished in UniWebView's words", line == 'event p1@PageFinished@{"identifier":"","resultCode":"200","data":"%s"}' % notice, line)
    status = [json.loads(s[7:]) for s in view.seen if s and s.startswith("status ")]
    check("page: status before each event", status and status[0] == {"id": "p1", "url": notice, "back": False, "forward": False, "finished": False}
          and status[-1] == {"id": "p1", "url": notice, "back": False, "forward": False, "finished": True}, status)
    view.seen.clear()
    check("page: the game's header field is sent", assets.saw(r"^/notice.html$", lambda h: h.get("X-Reincomp-Test") == "yes"))
    check("page: nothing is shown before show", not shown("^Bunker$"))
    game_out.none(r"^$", 1); game_out.seen.clear()  # what the game printed before is not about the page
    view.seen.clear()
    tell("page " + json.dumps({"action": "show", "id": "p1", "text": "fade-1"}))
    check("page: ShowTransitionFinished", view.expect(r"^event p1@ShowTransitionFinished@fade-1$", 10))
    over = over_game(10)
    check("page: drawn in its frame, scaled from the Unity screen size",
          wait(lambda: pixel(*inside, "page") == NOTICE, 15) and pixel(gg["x"] + gg["w"] // 4 + 5, gg["y"] + gg["h"] // 4 + 5) == NOTICE
          and pixel(gg["x"] + gg["w"] // 4 - 5, gg["y"] + gg["h"] // 4 - 5) == GAME, (pixel(*inside), pixel(*outside)))
    check("page: the game shows around it", pixel(*outside) == GAME, pixel(*outside))
    # As WebView2 on Windows, a page takes the keyboard when it shows and when it is clicked.
    def game_has_keys():
        return sh("xdotool", "getwindowfocus", "-f") == str(game_window)
    check("page: it takes the keyboard when it shows", wait(lambda: not game_has_keys(), 5) and game_out.expect("^focus out$", 5), sh("xdotool", "getwindowfocus", "-f"))
    check("page: the game is told a page has the keyboard", view.expect(r"^keys 1$", 5))
    box = (gg["x"] + gg["w"] // 4 + 60, gg["y"] + gg["h"] // 4 + 60)
    sh("xdotool", "mousemove", str(box[0]), str(box[1]), "click", "1")
    time.sleep(0.5)
    game_out.seen.clear()
    sh("xdotool", "type", "--delay", "50", "hello")
    check("page: typing reaches its text box", wait(lambda: assets.saw(r"^/typed\?v=hello$"), 5), [p for p, _ in assets.requests if "typed" in p])
    check("page: and not the game", game_out.none(r"^key ", 1))
    # Escape is the game's Back (issue 23): the keyboard goes back to the game, which is told of the press.
    view.seen.clear()
    sh("xdotool", "key", "Escape")
    check("page: Escape is the game's Back", view.expect(r"^escape$", 5))
    check("page: and gives the game the keyboard", wait(game_has_keys, 5) and view.expect(r"^keys 0$", 5), sh("xdotool", "getwindowfocus", "-f"))
    check("page: Escape is not typed into the page", game_out.none(r"^key Escape$", 1))
    sh("xdotool", "key", "y")
    check("page: then keys are the game's", game_out.expect(r"^key y$", 5))
    check("page: it stays until the game hides it", pixel(*inside, "page-after-escape") == NOTICE, pixel(*inside))
    sh("xdotool", "mousemove", str(inside[0]), str(inside[1]), "click", "1")
    check("page: a click on it takes the keyboard again", wait(lambda: not game_has_keys(), 5), sh("xdotool", "getwindowfocus", "-f"))
    sh("xdotool", "mousemove", str(outside[0]), str(outside[1]), "click", "1")
    check("page: a click beside it reaches the game", game_out.expect(r"^button 20 20$", 5))
    check("page: and gives the game the keyboard", wait(game_has_keys, 5), sh("xdotool", "getwindowfocus", "-f"))
    sh("xdotool", "key", "z")
    check("page: the game has the keys after a click beside the page", game_out.expect(r"^key z$", 5))
    assets.do("uniwebview://close?reason=1")
    check("page: a uniwebview link is a message for the game", view.expect(r"^event p1@MessageReceived@uniwebview://close\?reason=1$", 10))
    assets.do("https://example.invalid/elsewhere")
    check("page: another origin is not loaded", view.none(r"^event p1@Page", 2))
    tell("page " + json.dumps({"action": "load", "id": "p1", "text": assets.url + "/second.html"}))
    view.expect(r"^event p1@PageFinished@", 20)
    status = [json.loads(s[7:]) for s in view.seen if s and s.startswith("status ")]
    check("page: status knows it can go back", status and status[-1]["back"] is True and status[-1]["url"].endswith("/second.html"), status)
    view.seen.clear()
    tell("page " + json.dumps({"action": "back", "id": "p1"}))
    check("page: back", view.expect(r"^event p1@PageFinished@.*notice\.html", 20))
    tell("page " + json.dumps({"action": "load", "id": "p1", "text": assets.url + "/missing"}))
    line = view.expect(r"^event p1@PageErrorReceived@", 20)
    check("page: an HTTP error is PageErrorReceived", line and '"resultCode":"-1"' in line, line)
    tell("page " + json.dumps({"action": "load", "id": "p1", "text": "https://example.invalid/"}))
    check("page: only this computer's addresses are loaded", view.none(r"^event p1@Page", 2))
    tell("page " + json.dumps({"action": "load", "id": "p1", "text": notice}))
    view.expect(r"^event p1@PageFinished@", 20)
    tell("page " + json.dumps({"action": "frame", "id": "p1", "x": 0, "y": 0, "w": 800, "h": 450}))
    check("page: frame moves it", wait(lambda: pixel(*outside, "page-moved") == NOTICE and pixel(gg["x"] + gg["w"] - 20, gg["y"] + gg["h"] - 20) == GAME, 10))
    covered, restored = [], []
    for _ in range(5):
        tell("toggle")
        covered.append(bool(view.expect(r"^visible 1$", 10) and wait(lambda: pixel(gg["x"] + 300, gg["y"] + 50, "pane-over-page") == GAME_PAGE, 15)))
        tell("toggle")
        restored.append(bool(view.expect(r"^visible 0$", 10) and wait(lambda: pixel(*outside) == NOTICE and pixel(*inside) == GAME, 10)))
    check("page: hidden while the Bunker is open", all(covered), covered)
    check("page: back when the Bunker closes", all(restored), restored)
    tell("page " + json.dumps({"action": "alpha", "id": "p1", "x": 0}))
    check("page: alpha 0 hides it", wait(lambda: not shown("^Bunker$"), 10))
    tell("page " + json.dumps({"action": "alpha", "id": "p1", "x": 255}))
    check("page: alpha 255 shows it", wait(lambda: pixel(*outside) == NOTICE, 10))
    for action in ({"action": "background", "x": 0, "y": 0, "w": 0, "h": 0}, {"action": "clearcache"}, {"action": "externallinks", "x": 1},
                   {"action": "reload"}, {"action": "stop"}, {"action": "size", "w": 400, "h": 225}, {"action": "position", "x": 100, "y": 100}):
        tell("page " + json.dumps(dict(action, id="p1")))
    tell("page " + json.dumps({"action": "hide", "id": "p1", "text": "fade-2"}))
    check("page: HideTransitionFinished", view.expect(r"^event p1@HideTransitionFinished@fade-2$", 10) and wait(lambda: not shown("^Bunker$"), 10))
    tell("page " + json.dumps({"action": "destroy", "id": "p1"}))
    tell("page " + json.dumps({"action": "show", "id": "p1", "text": "late"}))
    check("page: destroyed pages take no commands", view.none(r"^event p1@", 1.5))
    check("still running", window.poll() is None, window.poll())

    # --- the game ends ---
    tell("toggle")
    view.expect(r"^visible 1$", 10)
    game.terminate()
    check("game closed: the pane closes", view.expect(r"^visible 0$", 10) and wait(lambda: not shown("^Bunker$"), 10))
    window.stdin.close()
    check("ends when the launcher closes its input", wait(lambda: window.poll() == 0, 15), window.poll())
    check("leaves no socket and no helper programs", not sock_path.exists() and wait(lambda: not sh("pgrep", "-f", "WebKitWebProcess"), 10))

    # --- a game the launcher did not announce, with a window that has no process id ---
    window = subprocess.Popen([RUNTIME / "bunker-window", WORK / "root", home, "--data", data, "--state", state, "--socket", sock_path, "--game-only"],
                              stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=log, text=True, env=env)
    out = Lines(window.stdout)
    check("game only: prints a window and shows none", out.expect(r"^window\t\d+$", 60) and not shown("^Nier Reincarnation$"))
    game = subprocess.Popen([FAKE_GAME, "640", "360", "--no-pid"], stdout=subprocess.PIPE, text=True, env=env)
    game_out = Lines(game.stdout)
    game_window = int(game_out.expect(r"^window \d+").split()[1])
    wait(lambda: geometry(game_window)["mapped"], 10)
    # No "player" line: whoever connects to the socket is taken for the game.
    wait(lambda: sock_path.exists(), 10)
    link = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    link.connect(str(sock_path))
    view = Lines(link.makefile("r", encoding="utf-8"))
    time.sleep(3)
    link.sendall(b"toggle\n")
    check("game only: an unannounced game is known by its socket, and a window without a process id by its name", view.expect(r"^visible 1$", 30) and
          wait(lambda: shown("^Bunker$") and geometry(shown("^Bunker$")[-1])["w"] == 640, 15))
    shot("game-only")
    game.terminate()
    window.stdin.close()
    check("game only: ends", wait(lambda: window.poll() == 0, 15), window.poll())

    for process in (openbox, xvfb):
        process.terminate()
    failed = [name for name, ok, _ in checks if not ok]
    print(f"\n{len(checks) - len(failed)} of {len(checks)} checks passed" + (": FAILED " + "; ".join(failed) if failed else ""))
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    if "--renderer" in sys.argv:
        sys.exit(renderer())
    main()
