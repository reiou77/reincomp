"""Add Bunker to a native Linux runtime: the launcher, Pod Programs and the Archive helper.

    python3 build/linux_player/bunker_runtime.py --runtime DIR --bunker CHECKOUT [--wheels DIR] [--window DIR] [--game-plan JSON] [--go GO]

CHECKOUT is a Bunker checkout at the release pinned in bunker.lock.json, after
its scripts/prepare.py. DIR is an unpacked runtime (web_runtime.py calls this
for the one it packs). The server, launcher and helper are built for x86-64 Linux
on any host. The packages are Linux wheels for CPython 3.12, from DIR given
with --wheels or else from PyPI.
"""
import argparse
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
NATIVE = HERE.parent / "native_player"
sys.path.insert(0, str(HERE.parent))
import game_regions
from native_release import (add_desktop_pages, archive_sources, checked_archive_import, overview_overlay,
                            prepare_desktop_app, server_overlay)

SKIP = shutil.ignore_patterns("__pycache__", "*.py[co]")


def prepare_archive_movies(app):
    """Request WebM only for the selected movie. Keep thumbnails and file links on the MP4."""
    archive = app / "archive"

    def adapt(path, before, after):
        text = path.read_text(encoding="utf-8")
        if text.count(before) != 1:
            raise ValueError(f"Check Linux movie playback against the new Bunker {path.name}")
        path.write_text(text.replace(before, after), encoding="utf-8")

    adapt(archive / "app.py", "def movie_file(name: str):", "def movie_file(name: str, webm: bool = False):")
    original = '        return FileResponse(target, media_type="video/mp4")'
    adapt(archive / "app.py", original, '''        if webm:
            from .linux_movie import webm as convert_movie
            converted = convert_movie(target, data_dir / "movies")
            if converted:
                return FileResponse(converted, media_type="video/webm")
''' + original)
    for template, url in (("movies.html", "/media/movie/{{ current.file }}"), ("cinema.html", "{{ current.url }}")):
        adapt(archive / "templates" / template, f'<video src="{url}"', f'<video src="{url}?webm=1"')
    shutil.copyfile(HERE / "archive_movie.py", archive / "linux_movie.py")


def build_linux_server(go, server, target, version, env, work):
    replacements = server_overlay(server, work)
    overlay = work / "linux-server-overlay.json"
    overlay.write_text(json.dumps({"Replace": {str(src): str(dst) for src, dst in replacements.items()}}), encoding="utf-8")
    subprocess.run([go, "build", "-trimpath", "-buildvcs=false", "-overlay=" + str(overlay),
                    "-ldflags=-s -w -X lunar-tear/server/internal/bunkerversion.Version=" + version,
                    "-o", target.resolve(), "./cmd/bunker-server"], cwd=server, env=env, check=True)
    target.chmod(0o755)


def add_bunker(runtime, bunker, work, wheels=None, go=None, window=None, game_plan=None):
    go = go or shutil.which("go")
    if not go:
        raise ValueError("Install Go or provide --go to compile the server, launcher and Archive helper")
    source = bunker / "android/app/src/main/python"
    server = bunker / "server"
    if not (source / "desktop_runtime.py").is_file() or not (source / "web").is_dir() or not (server / "gen/proto/gacha.pb.go").is_file():
        raise ValueError(f"{bunker} is not prepared: run scripts/prepare.py in the Bunker checkout")
    release = json.loads((ROOT / "bunker.lock.json").read_text())["bunker"]["release"]
    version = (bunker / "VERSION").read_text().strip()
    if "v" + version != release:
        raise ValueError(f"The Bunker checkout is {version}; bunker.lock.json pins {release}")
    env = {**os.environ, "GOOS": "linux", "GOARCH": "amd64", "CGO_ENABLED": "0"}
    plan = json.loads(game_plan.read_text()) if game_plan else None
    region = game_regions.identify(plan["apkSHA256"]) if plan else "global"
    if plan and plan.get("region", "global") != region:
        raise ValueError("Game plan region does not match its APK")

    def build(output, *what, cwd, overlay=None):
        subprocess.run([go, "build", "-trimpath", "-buildvcs=false", "-ldflags=-s -w",
                        *(["-overlay=" + str(overlay)] if overlay else []), "-o", str(output), *map(str, what)],
                       cwd=cwd, env=env, check=True)
        output.chmod(0o755)

    tags = ["-tags=reincomp_jp"] if region == "jp" else []
    build((runtime / "launcher").resolve(), *tags, ".", cwd=ROOT / "launcher")

    # The helper is the Windows one: the Archive's converters and the checked imports.
    work = work.resolve()
    work.mkdir(parents=True, exist_ok=True)
    build_linux_server(go, server, runtime / "bunker-server", version, env, work)
    archive = (server / "mobile/archive.go").resolve()
    checked = checked_archive_import(archive, work)
    overlay = work / "linux-archive-overlay.json"
    overlay.write_text(json.dumps({"Replace": {
        str(archive): str(checked),
        str(archive.with_name("resource_workers.go")): str(NATIVE / "resource_workers.go"),
        str(archive.with_name("resource_memory_linux.go")): str(HERE / "resource_memory_linux.go"),
        **{str(k): str(v) for k, v in overview_overlay(server, work).items()},
    }}), encoding="utf-8")
    tools = runtime / "tools"
    tools.mkdir(exist_ok=True)
    build((tools / "archive-media").resolve(), *archive_sources(server), cwd=server, overlay=overlay)
    if game_plan:
        # What Update and restart needs to make this release's game data from the player's own files:
        # the metadata patch of the browser kit's game plan and the web builder's master data fingerprint.
        profile = game_regions.PROFILES[region]
        tables = profile["masterTablesSHA256"]
        metadata = plan["metadata"]
        if metadata["sourceSHA256"] != profile["metadataSHA256"] or not re.fullmatch(r"[0-9a-f]{64}", metadata["patchedSHA256"]):
            raise ValueError("Unexpected game plan or master data fingerprint")
        update = {"metadata": metadata, "masterTablesSHA256": tables}
        if region == "jp":
            update["region"] = region
        (tools / "update.json").write_text(json.dumps(update))
        shutil.copyfile(ROOT / "recompiler/web/master_digest.py", tools / "master_digest.py")
    for src in (HERE / "run_pods.py", HERE / "patch_master.py", *(NATIVE / name for name in (
            "desktop_services.py", "desktop_display.py", "resource_setup.py", "resource-setup.html", "resource-setup.css"))):
        shutil.copyfile(src, tools / src.name)

    pods = runtime / "pods"
    if pods.exists():
        shutil.rmtree(pods)
    shutil.copytree(source, pods / "app", ignore=SKIP)
    prepare_desktop_app(pods / "app")
    add_desktop_pages(pods / "app")
    prepare_archive_movies(pods / "app")
    packages = pods / "packages"
    subprocess.run([sys.executable, "-m", "pip", "install", "--quiet", "--no-compile", "--target", str(packages),
                    "--only-binary=:all:", "--platform", "manylinux2014_x86_64", "--platform", "manylinux_2_28_x86_64",
                    "--python-version", "3.12",
                    "--implementation", "cp", *(["--no-index", "--find-links", str(wheels)] if wheels else []),
                    "-r", str(HERE / "pods-requirements.txt")], check=True)
    shutil.rmtree(packages / "bin", ignore_errors=True)
    licenses = runtime / "licenses/pods"
    licenses.mkdir(parents=True, exist_ok=True)
    installed = sorted(packages.glob("*.dist-info"))
    for info in installed:
        for path in info.rglob("*"):
            if path.is_file() and path.name.upper().startswith(("LICENSE", "LICENCE", "COPYING", "NOTICE")):
                shutil.copy2(path, licenses / f'{info.name.removesuffix(".dist-info")}-{path.name}')
    if window:
        # The window helper and its bundled WebKit (bundle_webkit.py).
        shutil.copy2(window / "bunker-window", runtime / "bunker-window")
        (runtime / "bunker-window").chmod(0o755)
        if (runtime / "webkit").exists():
            shutil.rmtree(runtime / "webkit")
        shutil.copytree(window / "webkit", runtime / "webkit")
    (pods / "VERSION").write_text(f"Bunker {version}\n" + "".join(
        info.name.removesuffix(".dist-info") + "\n" for info in installed))


def check(runtime):
    """Import what Pod Programs needs with the runtime's own Python (x86-64 Linux only)."""
    pods = runtime / "pods"
    subprocess.run([runtime / "python/bin/python3", "-IB", "-c",
                    "import sys; sys.path[:0] = sys.argv[1:]; import fastapi, pydantic, uvicorn, jinja2, multipart, "
                    "Crypto.Cipher.AES, msgpack, lz4.block, android_runtime, desktop_runtime",
                    pods / "app", pods / "packages"], check=True)


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--runtime", type=Path, required=True)
    p.add_argument("--bunker", type=Path, required=True)
    p.add_argument("--wheels", type=Path)
    p.add_argument("--window", type=Path, help="folder with bunker-window and webkit/ (default: no Bunker window)")
    p.add_argument("--game-plan", type=Path, help="the browser kit's game-plan.json (default: a runtime that cannot update in place)")
    p.add_argument("--work", type=Path, help="scratch folder for the build (default: a folder beside the runtime)")
    p.add_argument("--go")
    a = p.parse_args()
    add_bunker(a.runtime, a.bunker, a.work or a.runtime.with_name(a.runtime.name + "-bunker-build"), a.wheels, a.go, a.window, a.game_plan)
