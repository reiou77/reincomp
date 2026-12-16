"""Exercise a packaged Bunker manager on a temporary copy of Global game data.

Run once per target. Point --app at the staged app, never a live player process.
The supplied master, revisions and ZIPs are read only. No save file is needed.
"""
import argparse
from contextlib import redirect_stdout
import hashlib
import json
from pathlib import Path
import shutil
import sys
import tempfile


def sha(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").digest()


def verify(args, temp):
    sys.path.insert(0, str(args.app.resolve()))
    if args.packages:
        sys.path.insert(1, str(args.packages.resolve()))
    import android_runtime as runtime
    save = temp/"save"
    save.mkdir()
    tools = temp/"tools"
    config = runtime.configure(save, temp/"assets", tools, None)
    config.REVISIONS_DIR = args.revisions.resolve()
    master = config.find_master_data_bin()
    assert master.resolve().is_relative_to(temp)
    master.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(args.master, master)
    runtime.game_live = lambda: False

    from fastapi.testclient import TestClient
    import android_mods as mods
    from external_mods import pages, stories, stages
    origin = "http://127.0.0.1:23456"
    app = runtime.create_app("temporary", origin)
    pages.install(app, tools, args.target)
    client = TestClient(app, base_url=origin, headers={"origin": origin})
    client.cookies.set("lunar_tools", "temporary")

    def catalog():
        result = client.get("/external-mods/library").raise_for_status().json()
        assert not result["errors"], result["errors"]
        assert result["platform"] == args.target
        return result

    def upload(path):
        with path.open("rb") as stream:
            response = client.post("/external-mods/import", files={"file": (path.name, stream)})
        assert response.status_code == 200, (path, response.text[:400])
        result = response.json()
        assert "id" in result, f"Duplicate project ID in {path}"
        return result["id"]

    def apply(enabled):
        rows = {m["id"]: m for m in catalog()["mods"]}
        choices = []
        for key in dict.fromkeys([*enabled, *rows]):
            row = rows[key]
            choices.append(dict(id=key, enabled=key in enabled, digest=row["digest"], values=row["values"]))
        result = client.post("/external-mods/apply", json=choices)
        assert result.status_code == 200, result.text[:400]
        after = catalog()
        assert after["active"] == enabled and not after["restore"]
        assert all(row["enabled"] == (row["id"] in enabled) for row in after["mods"])
        return result.json()["rebuilt"]

    # Test the release's real importer and rollback paths using only the supplied files.
    # The verifier never authorizes a native plugin or starts the game.
    try:
        mods.write_settings(dict(mods.OFF, storyFriends=True))
        base = mods.read_settings()
        original = sha(master)
        assert not catalog()["mods"]
        paths = list(args.pack)
        if args.packs:
            paths.extend(sorted(args.packs.rglob("*.zip")))
        if not paths:
            raise ValueError("Supply a pack ZIP or a directory containing ZIPs")
        keys = [upload(path) for path in paths]
        entries = catalog()["mods"]
        assert len(entries) == len(paths) and not any(m["enabled"] for m in entries)
        if any(row["native"] for row in entries):
            raise ValueError("Native plugins require manual review. Use mod_pack.py for import checks.")
        for group in ([keys] if args.together else [[key] for key in keys]):
            apply(group)
            assert not apply(group), "Applying an unchanged selection triggered another rebuild"
            assert mods.read_settings() == base
            apply([])
            assert sha(master) == original and mods.read_settings() == base
            assert not (tools / stories.INDEX).exists()
            assert not (tools / stages.INDEX).exists()
        return keys
    finally:
        client.close()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ("app", "master", "revisions"):
        parser.add_argument("--" + arg, type=Path, required=True)
    parser.add_argument("--target", choices=("windows", "linux", "android", "ios"), required=True)
    parser.add_argument("--packages", type=Path)
    parser.add_argument("--packs", type=Path, help="Directory containing individual data-only ZIPs")
    parser.add_argument("--pack", action="append", type=Path, default=[], help="Individual pack ZIP, repeatable")
    parser.add_argument("--together", action="store_true", help="Enable the listed packs together in the given order")
    args = parser.parse_args()
    if not (args.packs or args.pack) or (args.packs and not args.packs.is_dir()):
        parser.error("Supply --pack FILE or --packs DIRECTORY")
    if not __debug__:
        raise RuntimeError("Run this check with assertions enabled")
    sys.dont_write_bytecode = True
    with tempfile.TemporaryDirectory() as work, tempfile.TemporaryFile(mode="w+", encoding="utf-8") as log:
        with redirect_stdout(log):
            verified = verify(args, Path(work).resolve())
    print("PASS", args.target, "import, apply, reapply and restore", ", ".join(verified))
