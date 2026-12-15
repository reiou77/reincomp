"""Rebuild a portable update with Bunker's published browser compiler and local inputs."""
import contextlib
import hashlib
import hmac
import http.server
import json
import mimetypes
import os
from pathlib import Path
import re
import secrets
import shutil
import struct
import subprocess
import sys
import tempfile
import threading
import time
import urllib.request


SITE = "https://veritr1x.github.io/bunker/"
SHA = re.compile(r"[0-9a-f]{64}")
LIMIT = 4 * 1024**3
CHUNK = 1024**2


def fetch(base, name, limit, digest=None):
    with urllib.request.urlopen(base + name, timeout=90) as response:
        data = response.read(limit + 1)
    if len(data) > limit or (digest and hashlib.sha256(data).hexdigest() != digest):
        raise ValueError("Release file failed verification: " + name)
    return data


def edge_path():
    for variable in ("ProgramFiles(x86)", "ProgramFiles", "LOCALAPPDATA"):
        edge = Path(os.environ.get(variable, "")) / "Microsoft/Edge/Application/msedge.exe"
        if edge.is_file():
            return edge
    raise FileNotFoundError("Install Microsoft Edge to build this update.")


@contextlib.contextmanager
def browser_job(args):
    """Own only this build's Edge process tree, including a relaunched browser."""
    import _winapi
    import ctypes as c
    from ctypes import wintypes as w

    class BasicLimits(c.Structure):
        _fields_ = [("time_limits", c.c_int64 * 2), ("flags", w.DWORD),
                    ("working_set_limits", c.c_size_t * 2), ("active_limit", w.DWORD),
                    ("affinity", c.c_size_t), ("priority", w.DWORD), ("scheduling", w.DWORD)]

    class ExtendedLimits(c.Structure):
        _fields_ = [("basic", BasicLimits), ("io_counters", c.c_uint64 * 6),
                    ("memory_limits", c.c_size_t * 4)]

    class BasicAccounting(c.Structure):
        _fields_ = [("times", c.c_int64 * 4), ("page_faults", w.DWORD), ("total", w.DWORD),
                    ("active", w.DWORD), ("terminated", w.DWORD)]

    kernel = c.WinDLL("kernel32", use_last_error=True)
    kernel.CreateJobObjectW.restype = w.HANDLE
    job = w.HANDLE(kernel.CreateJobObjectW(None, None))
    if not job:
        raise c.WinError(c.get_last_error())

    def active():
        info = BasicAccounting()
        if not kernel.QueryInformationJobObject(job, 1, c.byref(info), c.sizeof(info), None):
            raise c.WinError(c.get_last_error())
        return info.active != 0

    try:
        limits = ExtendedLimits()
        limits.basic.flags = 0x2000  # JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE
        if not kernel.SetInformationJobObject(job, 9, c.byref(limits), c.sizeof(limits)):
            raise c.WinError(c.get_last_error())
        # Assign Edge before its first thread can spawn another process and exit.
        process, thread, _, _ = _winapi.CreateProcess(str(args[0]), subprocess.list2cmdline(args),
            None, None, False, 0x4 | subprocess.CREATE_NO_WINDOW, None, None, subprocess.STARTUPINFO())
        try:
            if not kernel.AssignProcessToJobObject(job, w.HANDLE(process)):
                error = c.WinError(c.get_last_error())
                _winapi.TerminateProcess(process, 1)
                raise error
            if kernel.ResumeThread(w.HANDLE(thread)) == -1:
                raise c.WinError(c.get_last_error())
        finally:
            _winapi.CloseHandle(thread)
            _winapi.CloseHandle(process)
        try:
            yield active
        finally:
            if not kernel.TerminateJobObject(job, 0):
                raise c.WinError(c.get_last_error())
            # Let the browser release its private profile before removing it.
            deadline = time.monotonic() + 5
            while active() and time.monotonic() < deadline:
                time.sleep(.05)
    finally:
        _winapi.CloseHandle(job.value)


def rebuild(root, output, version, manifest_hash, base=SITE, cancel=None, expected_exe=None, launcher_origin=None):
    if launcher_origin is not None and not re.fullmatch(r"http://127\.0\.0\.1:[0-9]{1,5}", launcher_origin):
        raise ValueError("Invalid launcher origin")
    if not SHA.fullmatch(manifest_hash):
        raise ValueError("Invalid Windows runtime digest")
    region = "jp" if root.name == ".bunker-player-jp" else "global"
    # Keep the private worker's URLs stable. Only the verified upstream kit
    # differs between editions. Both use the same Bunker notices.
    def remote(key):
        if region == "jp" and key.startswith("windows/"):
            return "windows-jp/" + key[len("windows/"):]
        return key

    runtime_bytes = fetch(base, remote("windows/runtime/runtime.json"), CHUNK, manifest_hash)
    runtime = json.loads(runtime_bytes)
    expected = runtime["sourceExeSHA256"]
    if expected_exe is not None and expected != expected_exe:
        raise ValueError("The Windows runtime does not match the published reincomp player")
    if not SHA.fullmatch(expected) or not SHA.fullmatch(runtime["kitSHA256"]):
        raise ValueError("Invalid Windows release manifest")
    kit_bytes = fetch(base, remote("windows/kit.json"), CHUNK, runtime["kitSHA256"])
    kit = json.loads(kit_bytes)
    if kit["bunkerVersion"] != version or kit.get("preparedRuntimeFormat") != 1 or kit.get("region", "global") != region:
        raise ValueError("The Windows kit does not match this release")
    files = {"windows/" + key: digest for key, digest in kit["files"].items()
             if re.fullmatch(r"[\w.+/-]+", key) and ".." not in key.split("/") and SHA.fullmatch(digest)}
    for i, part in enumerate(runtime["parts"], 1):
        if not SHA.fullmatch(part["sha256"]):
            raise ValueError("Invalid runtime part checksum")
        files[f"windows/runtime/runtime.part{i:03}"] = part["sha256"]
    notices = fetch(base, "bundles/notices.json", CHUNK)
    notice_parts = {"bundles/" + p for p in json.loads(notices)["parts"]
                    if re.fullmatch(r"notices\.zip(?:\.\d+)?", p)}
    memory = {"windows/runtime/runtime.json": runtime_bytes, "windows/kit.json": kit_bytes,
              "bundles/notices.json": notices}
    inputs = {"apk": root / "data/game-sound.apk", "master": root / "data/original-master.bin.e"}
    prefix = "/" + secrets.token_hex(24) + "/"
    worker = b"""
import {compileWindows} from './windows/compiler.mjs';
const read = async name => { const r=await fetch(name); if(!r.ok)throw Error('Could not read '+name); return r.blob(); };
try {
  const blob=await compileWindows({apk:await read('apk'),master:await read('master'),
    preparedRuntime:HASH,log:value=>fetch('progress',{method:'POST',body:value})});
  const r=await fetch('result',{method:'POST',body:blob});
  if(!r.ok)throw Error(await r.text());
} catch(e) { await fetch('failed',{method:'POST',body:String(e.message||e)}); }
""".replace(b"HASH", json.dumps(manifest_hash).encode())
    memory.update({"": b'<script src="start.js"></script>', "build.mjs": worker,
                   "start.js": b"new Worker('./build.mjs',{type:'module'}).onerror=e=>fetch('failed',{method:'POST',body:e.message});"})
    finished = threading.Event()
    worker_loaded = threading.Event()
    failure = []

    class Handler(http.server.BaseHTTPRequestHandler):
        def log_message(self, *args):
            pass

        def reply(self, code, length, mime="text/plain"):
            self.send_response(code)
            self.send_header("Content-Type", mime)
            self.send_header("Content-Length", str(length))
            self.send_header("Cache-Control", "no-store")
            self.send_header("Content-Security-Policy", "default-src 'none'; script-src 'self' 'unsafe-eval'; "
                             "worker-src 'self' blob:; connect-src 'self'; frame-ancestors " + (launcher_origin or "'none'"))
            self.end_headers()

        def route(self):
            if self.headers.get("Host") == authority and self.path.startswith(prefix):
                return self.path[len(prefix):]
            return None

        def do_GET(self):
            key = self.route()
            if key == "build.mjs":
                worker_loaded.set()
            if key not in inputs and key not in memory and key not in files and key not in notice_parts:
                self.reply(404, 0)
                return
            try:
                if key in inputs:
                    with inputs[key].open("rb") as src:
                        self.reply(200, os.fstat(src.fileno()).st_size, "application/octet-stream")
                        shutil.copyfileobj(src, self.wfile, CHUNK)
                    return
                body = memory[key] if key in memory else fetch(base, remote(key), 128 * CHUNK, files.get(key))
                mime = ("application/javascript" if key.endswith((".js", ".mjs")) else
                        "text/html" if not key else mimetypes.guess_type(key)[0] or "application/octet-stream")
                self.reply(200, len(body), mime)
                self.wfile.write(body)
            except (BrokenPipeError, ConnectionResetError):
                return
            except Exception as err:
                failure.append(str(err))
                finished.set()

        def do_POST(self):
            key = self.route()
            if key not in ("progress", "failed", "result") or self.headers.get("Origin") != "http://" + authority:
                self.reply(403, 0)
                return
            try:
                size = int(self.headers.get("Content-Length", "-1"))
                if size < 0 or size > (LIMIT if key == "result" else 8192):
                    raise ValueError("Invalid update response size")
                if key == "result":
                    digest = hashlib.sha256()
                    with output.open("xb") as out:
                        while size:
                            block = self.rfile.read(min(size, CHUNK))
                            if not block:
                                raise ValueError("Incomplete Windows update")
                            size -= len(block)
                            digest.update(block)
                            out.write(block)
                        out.flush()
                        os.fsync(out.fileno())
                    if not hmac.compare_digest(digest.hexdigest(), expected):
                        raise ValueError("The rebuilt executable differs from the published release")
                else:
                    message = self.rfile.read(size).decode("utf-8", "replace")
                    if key == "failed":
                        raise ValueError(message)
                    print(message, flush=True)
                self.reply(200, 0)
            except Exception as err:
                failure.append(str(err))
                self.reply(400, 0)
            finally:
                if key != "progress" or failure:
                    finished.set()

    with http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler) as server:
        authority = "127.0.0.1:" + str(server.server_port)
        threading.Thread(target=server.serve_forever, daemon=True).start()
        try:
            url = "http://" + authority + prefix
            with contextlib.ExitStack() as stack:
                browser_active = None
                if launcher_origin:
                    print("UPDATE_PAGE " + url, flush=True)
                else:
                    # Standalone developer builds have no launcher window.
                    profile = stack.enter_context(tempfile.TemporaryDirectory(prefix="bunker-update-edge-", ignore_cleanup_errors=True))
                    browser_active = stack.enter_context(browser_job([
                        edge_path(), "--headless=new", "--no-first-run", "--disable-extensions",
                        "--disable-background-networking", "--disable-sync", "--no-proxy-server",
                        "--host-resolver-rules=MAP * ~NOTFOUND, EXCLUDE 127.0.0.1", "--user-data-dir=" + profile, url]))
                start = time.monotonic()
                while not finished.wait(.5):
                    if cancel and cancel.is_set():
                        raise RuntimeError("Update canceled")
                    if launcher_origin and not worker_loaded.is_set() and time.monotonic() - start > 90:
                        raise RuntimeError("The launcher could not open the update page. Reopen the launcher and try again.")
                    if (browser_active and not browser_active()) or time.monotonic() - start > 1800:
                        raise RuntimeError("The local update build did not finish")
                if failure:
                    raise RuntimeError(failure[0])
        finally:
            server.shutdown()
    return expected


RENAME_TIMEOUT = 60


def rename_error(step, error):
    code = getattr(error, "winerror", None)
    if code in (32, 33):
        reason = "Another program, such as antivirus, is holding the file open. Retry the update."
    elif code == 5:
        reason = "Access denied. Check that you can write to the player folder."
    else:
        reason = error.strerror or str(error)
    return f"{step} failed (WinError {code}): {reason}" if code is not None else f"{step} failed: {error}"


def retry_rename(step, operation):
    deadline = time.monotonic() + RENAME_TIMEOUT
    while True:
        try:
            operation()
            return
        except OSError as error:
            if getattr(error, "winerror", None) not in (32, 33) or time.monotonic() >= deadline:
                raise RuntimeError(rename_error(step, error)) from error
            time.sleep(.25)


def restore_player_name(old, exe):
    """Recover even if a scanner permits reading old.exe but denies renaming it."""
    try:
        os.link(old, exe)
    except FileExistsError:
        raise
    except OSError:
        # Filesystems without hard links can still publish a complete copy.
        recovery = old.with_name("restore.exe")
        shutil.copy2(old, recovery)
        os.rename(recovery, exe)


def swap_player(stage, exe, old):
    def install():
        # Windows permits moving a running image to a free name. Never replace
        # an existing backup or a file another process created at the target.
        retry_rename("move old aside", lambda: os.rename(exe, old))
        try:
            os.rename(stage, exe)
        except OSError as install_error:
            # Restore the launchable name *before* waiting for the next attempt.
            try:
                retry_rename("rollback", lambda: os.rename(old, exe))
            except RuntimeError as rollback_error:
                try:
                    restore_player_name(old, exe)
                except OSError as recovery_error:
                    raise RuntimeError(f"{rename_error('move new in', install_error)}\n{rollback_error}\n"
                                       f"Original player kept at {old}. {recovery_error}") from recovery_error
                if stage.name == "player.exe":
                    with contextlib.suppress(OSError):
                        stage.unlink()
                raise RuntimeError(f"{rename_error('move new in', install_error)}\n{rollback_error}\n"
                                   "The original player was restored.") from rollback_error
            raise

    retry_rename("move new in", install)


def split_package(stage):
    """Cut a rebuilt one-file player where its executable ends. The package moves to player.pak beside it."""
    size = stage.stat().st_size
    with stage.open("r+b") as source:
        source.seek(max(size - 28, 0))
        footer = source.read(28)
        magic, manifest, body = struct.unpack("<16sIQ", footer) if len(footer) == 28 else (b"", 0, 0)
        start = size - 28 - manifest - body
        if magic != b"BUNKER.WINDOWS.1" or start <= 0:
            raise ValueError("The staged game update has no player package")
        data = stage.with_name("player.pak")
        with data.open("xb") as out:
            source.seek(start)
            shutil.copyfileobj(source, out, CHUNK)
            out.flush()
            os.fsync(out.fileno())
        source.truncate(start)
        source.flush()
        os.fsync(source.fileno())
    return data


def check_package_access(current):
    """Ask Windows for rename access without changing the existing package."""
    import _winapi
    import stat
    if current.stat().st_file_attributes & stat.FILE_ATTRIBUTE_READONLY:
        raise RuntimeError(f"{current.name} is read-only. Clear Read-only in its Properties and retry the update.")
    # MoveFileEx can report ACCESS_DENIED for a destination opened without
    # delete sharing. CreateFile distinguishes this from a permission failure.
    delete, share_all = 0x10000, 0x7
    handle = _winapi.CreateFile(str(current), delete, share_all, 0, _winapi.OPEN_EXISTING, 0, 0)
    _winapi.CloseHandle(handle)


def swap_split_player(stage, exe, current, old):
    data = split_package(stage)

    def install():
        check_package_access(current)
        # Keep the old package intact until both executable renames succeed.
        swap_player(stage, exe, old)
        try:
            os.replace(data, current)
        except OSError as error:
            # Restore the original pair before waiting on a newly acquired lock.
            try:
                swap_player(old, exe, stage)
            except RuntimeError as rollback:
                raise RuntimeError(f"{rename_error('replace ' + current.name, error)}\n"
                                   f"Could not restore the previous launcher from {old}. {rollback}") from rollback
            if getattr(error, "winerror", None) == 5:
                check_package_access(current)
            raise

    retry_rename("replace " + current.name, install)


def apply_update(stage, exe, digest, parent, args, guard=None, root=None):
    import ctypes
    from ctypes import wintypes
    kernel = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel.OpenProcess.restype = wintypes.HANDLE
    kernel.WaitForSingleObject.argtypes = [wintypes.HANDLE, wintypes.DWORD]
    kernel.CloseHandle.argtypes = [wintypes.HANDLE]
    handle = kernel.OpenProcess(0x100000, False, parent)
    if handle:
        try:
            if kernel.WaitForSingleObject(handle, 120000) != 0:
                raise TimeoutError("The previous game is still open")
        finally:
            kernel.CloseHandle(handle)
    with stage.open("rb") as f:
        if hashlib.file_digest(f, "sha256").hexdigest() != digest:
            raise ValueError("The staged game update changed")
    current = exe.with_suffix(".pak")
    old = stage.with_name("old.exe")
    if current.is_file():
        swap_split_player(stage, exe, current, old)
    else:
        swap_player(stage, exe, old)
    # Clear prior failures only after both renames succeed, before the new
    # launcher can read an old error and display it as the current result.
    data = (root or exe.parent / ".bunker-player") / "data"
    for name in ("update-error.txt", "last-update-error.log"):
        with contextlib.suppress(OSError):
            (data / name).unlink()
    if guard is not None:
        # CPython's standard streams do not own their underlying descriptors.
        os.close(guard.fileno())
    if stage.parent.parent == exe.parent and stage.parent.name.startswith((".bunker-update-", ".bunker-jp-update-")):
        with contextlib.suppress(OSError):
            (stage.parent / "old.exe").unlink()
        with contextlib.suppress(OSError):
            (stage.parent / ".active").unlink()
        with contextlib.suppress(OSError):
            stage.parent.rmdir()
    return subprocess.Popen([exe, *args], cwd=exe.parent)


if __name__ == "__main__":
    mode, root, *args = sys.argv[1:]
    root = Path(root)
    try:
        if mode == "build":
            cancel = threading.Event()
            def watch_launcher():
                os.read(0, 1)
                cancel.set()
            threading.Thread(target=watch_launcher, daemon=True).start()
            base = "https://veritr1x.github.io/reincomp/" if args[5:] == ["jp-site"] and root.name == ".bunker-player-jp" else SITE
            print("VERIFIED " + rebuild(root, Path(args[0]), args[1], args[2], cancel=cancel, base=base,
                                        expected_exe=args[3], launcher_origin=args[4]), flush=True)
        elif mode == "apply":
            apply_update(Path(args[0]), Path(args[1]), args[2], int(args[3]), args[4:], guard=sys.stdin, root=root)
        else:
            raise ValueError("Unknown update operation")
    except Exception as error:
        if mode == "apply":
            (root / "data/update-error.txt").write_text(str(error), encoding="utf-8")
        sys.exit(str(error))
