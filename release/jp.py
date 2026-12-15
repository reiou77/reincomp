"""Pack a tested JP desktop candidate without changing the published Global pins.

The player EXE stays private. Only the translated runtime is extracted from it.
Pass the resulting jp.lock.json to the local offline and RecompLauncher builds.
"""
import argparse
import hashlib
import json
from pathlib import Path
import struct
import sys
import tarfile
from zipfile import ZipFile, ZIP_DEFLATED

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT / "build"), str(ROOT / "recompiler/web")]
from check_player import check_kit
from desktop_release import VERSION, WEB, check_region, desktop_release
from game_regions import PROFILES, digest
from portable_inputs import PORTABLE
from prepare_runtime_pack import prepare


def check_player_pair(exe, plan):
    """Confirm the accepted player was made with the JP originals and metadata."""
    profile = PROFILES["jp"]
    expected = {"data/game-sound.apk": profile["apkSHA256"],
                "data/original-master.bin.e": profile["masterSHA256"],
                "data/storage/files/il2cpp/Metadata/global-metadata.dat": plan["metadata"]["patchedSHA256"]}
    with exe.open("rb") as src:
        src.seek(-28, 2)
        magic, header, size = struct.unpack("<16sIQ", src.read(28))
        start = src.tell() - 28 - header - size
        if magic != b"BUNKER.WINDOWS.1" or start < 512 or not 0 < header <= 32 * 1024**2:
            raise ValueError("Expected a complete portable Windows build")
        src.seek(start + size)
        files = json.loads(src.read(header))["files"]
        for item in files:
            length = item.get("storedSize", item["size"])
            if item["path"] in expected:
                src.seek(start)
                h = hashlib.sha256()
                left = length
                while left > 0:
                    piece = src.read(min(left, 4 * 1024**2))
                    if not piece:
                        raise ValueError("Truncated player package")
                    h.update(piece)
                    left -= len(piece)
                if h.hexdigest() != expected.pop(item["path"]):
                    raise ValueError("Wrong JP player input: " + item["path"])
            start += length
    if expected:
        raise ValueError("Incomplete JP player")


def check_linux(pin_path, plan):
    linux = json.loads(pin_path.read_bytes())
    if (linux["asset"] != f"reincomp-linux-jp-x86_64-{VERSION}.tar.gz" or linux["reincompVersion"] != VERSION
            or linux["bunkerVersion"] != PORTABLE["bunkerVersion"]):
        raise ValueError("Mismatched JP Linux release")
    archive = pin_path.with_name(linux["asset"])
    if archive.stat().st_size != linux["size"] or digest(archive) != linux["sha256"]:
        raise ValueError("JP Linux archive does not match its release pin")
    with tarfile.open(archive, "r|gz") as package:
        for item in package:
            if item.name == "tools/update.json" and item.isfile():
                update = json.loads(package.extractfile(item).read())
                if (update.get("region") == "jp" and update["metadata"] == plan["metadata"] and
                        update["masterTablesSHA256"] == PROFILES["jp"]["masterTablesSHA256"]):
                    return linux
                break
    raise ValueError("JP Linux and Windows builds expect different game files")


def pack(args):
    if args.out.exists():
        raise ValueError("Choose a fresh candidate directory")
    kit = args.kit.resolve()
    manifest = json.loads((kit / "kit.json").read_bytes())
    if manifest.get("region") != "jp":
        raise ValueError("Expected a JP compiler kit")
    plan = json.loads((kit / "game-plan.json").read_bytes())
    if digest(args.exe) != args.exe_sha256:
        raise ValueError("Expected the SHA-256 of the gameplay-tested portable player")
    check_player_pair(args.exe, plan)
    check_kit(kit)
    linux = check_linux(args.linux_release, plan)
    args.out.mkdir(parents=True)
    bunker = PORTABLE["bunkerVersion"]
    archive = args.out / f"bunker-windows-jp-browser-{bunker}-reincomp-{VERSION}.zip"
    with ZipFile(archive, "x", compression=ZIP_DEFLATED, compresslevel=5) as z:
        z.write(kit / "kit.json", "kit.json")
        for name, sha in sorted(manifest["files"].items()):
            source = (kit / name).resolve()
            if (not source.is_relative_to(kit) or source.relative_to(kit).as_posix() != name or
                    name.startswith("runtime/") or source.suffix.lower() in {".apk", ".ipa", ".db", ".so", ".e", ".exe"}
                    or digest(source) != sha):
                raise ValueError("Invalid public kit member: " + name)
            z.write(source, name)
    with ZipFile(archive) as z:
        check_region(z, "jp")
    runtime = prepare(args.exe, args.exe_sha256, kit / "kit.json", args.out / "runtime")
    pin = {"portable": {"bunkerVersion": bunker, "runtimeManifestSHA256": runtime, "sha256": args.exe_sha256},
           "linuxRuntime": linux, "browserKit": {"file": archive.name, "sha256": digest(archive)},
           "workers": {name: digest(args.web / name) for name in WEB}}
    lock = args.out / "jp.lock.json"
    lock.write_text(json.dumps({"jp": pin}, indent=2) + "\n", encoding="utf-8")
    desktop_release("jp", lock)
    print(lock)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for flag in ("kit", "exe", "linux-release", "web", "out"):
        parser.add_argument("--" + flag, type=Path, required=True)
    parser.add_argument("--exe-sha256", required=True)
    pack(parser.parse_args())
