"""Assemble the desktop summon preview in a new folder with no game or save data.

Run from the extracted desktop ZIP. The supplied Global revision is read only.
The output is a file overlay for a disposable copy of the pinned desktop build.
"""

import argparse
import hashlib
import json
from pathlib import Path
import re
import shutil
import tempfile
from zipfile import ZipFile

HERE = Path(__file__).resolve().parent
PODS = ("android_content.py", "bunker_content.py", "desktop_japanese.json",
        "web/static/css/content.css", "web/static/js/content.js", "web/templates/patcher.html")
SERVERS = {"windows": "server/bunker-server.exe", "linux": "bunker-server"}
BUNDLE = re.compile(r"ui\)gacha\)(en|ja)\)(limited_[0-9]+|step_up_[0-9]+)\)"
                    r"(banner|mom_banner|title_logo|appeal\)(?:[0-9]{4}|step_up))")
# Rebuilt Japanese summon art the client lost (japanese_artwork.json). A pack
# may leave it out; one that has it has all of it.
JAPANESE = {f"ui)gacha)ja){key}){part}" for key, parts in (
    ("limited_12", ("banner", "mom_banner", "title_logo")),
    ("limited_16", ("banner", "mom_banner", "title_logo", "appeal)0001"))) for part in parts}


def sha(data):
    return hashlib.sha256(data).hexdigest()


def stage(source, revision, output, platform):
    """Verify every selected file, then publish the overlay in one rename."""
    source, revision, output = (Path(p).resolve() for p in (source, revision, output))
    if output.exists() or output.is_relative_to(revision) or output.is_relative_to(source):
        raise ValueError("use a new staging directory outside the revision and the extracted pack")

    sums = json.loads((source / "sha256.json").read_text(encoding="utf-8"))

    def checked(relative):
        path = source / relative
        if not path.resolve(strict=True).is_relative_to(source):
            raise ValueError(f"file outside the package: {relative}")
        data = path.read_bytes()
        if sha(data) != sums[Path(relative).as_posix()]:
            raise ValueError(f"checksum mismatch: {relative}")
        return data

    index = json.loads(checked("summons-index.json"))
    raw = (revision / "list.bin").read_bytes()
    if sha(raw) != index["original"]:
        raise ValueError("expected the original Global list.bin for this preview")
    delta = checked("summons-index.bin")
    offset = index["insertAt"]
    tags = index["tags"]
    skip = tags["recordBytes"]
    if not 0 < offset < offset + skip < len(raw) or len(delta) != index["extraBytes"]:
        raise ValueError("invalid index offset or length")
    merged = raw[:offset] + delta + raw[offset + skip:]
    if sha(merged) != index["merged"]:
        raise ValueError("the combined list.bin failed verification")
    original_tags = (revision / "resources/tag.txt").read_bytes()
    if sha(original_tags) != tags["original"]:
        raise ValueError("expected the matching original Global resources/tag.txt")
    panel_tags = original_tags + tags["append"].encode("ascii")
    if (sha(panel_tags) != tags["merged"] or len(panel_tags) != tags["bytes"]
            or hashlib.md5(panel_tags).hexdigest() != tags["md5"]):
        raise ValueError("the combined tag.txt failed verification")

    rules = json.loads(checked("pods/app/desktop_japanese.json"))
    campaigns = {r["asset"] for r in rules}
    japanese = set(index.get("japanese", []))
    if japanese and japanese != JAPANESE:
        raise ValueError("unexpected rebuilt Japanese summon art")
    if len(rules) != 26 or len(campaigns) != 26 or len(index["entries"]) != 117 + len(japanese):
        raise ValueError("expected 26 JP only summons and 117 English bundles")
    names = set()
    server = SERVERS[platform]
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output.parent) as scratch:
        root = Path(scratch) / "preview"
        runtime = root if platform == "windows" else root / "runtime"
        assets = root / ("data/assets" if platform == "windows" else ".reincomp/resources")
        dest = assets / "assets/revisions/0"
        for item in index["entries"]:
            name = item["name"]
            match = BUNDLE.fullmatch(name)
            known = name in japanese if match and match[1] == "ja" else bool(match) and match[2] in campaigns
            if not known or name in names:
                raise ValueError(f"invalid or duplicate summon bundle: {name}")
            names.add(name)
            file = Path("assetbundle", *name.split(")")).with_suffix(".assetbundle")
            if (revision / file).exists():
                raise ValueError(f"bundle already present: {file}")
            data = checked(file)
            if len(data) != item["bytes"] or hashlib.md5(data).hexdigest() != item["md5"]:
                raise ValueError(f"asset differs from its index: {file}")
            (dest / file).parent.mkdir(parents=True, exist_ok=True)
            (dest / file).write_bytes(data)
        for key in campaigns:
            for part in ("banner", "mom_banner", "title_logo"):
                if f"ui)gacha)en){key}){part}" not in names:
                    raise ValueError(f"missing {part} for {key}")
        grouped = {}
        for name in names:
            if ")appeal)" in name:
                tag = name.rsplit(")", 1)[0].replace(")", "/")
                grouped.setdefault(tag, []).append(name)
        expected = "".join(k + "," + ",".join(sorted(v)) + "\n" for k, v in sorted(grouped.items()))
        jp_tags = {n.rsplit(")", 1)[0] for n in japanese if ")appeal)" in n}
        if len(grouped) != 24 + len(jp_tags) or tags["append"] != expected:
            raise ValueError("the panel tags do not match the English bundles")
        (dest / "resources").mkdir()
        (dest / "resources/tag.txt").write_bytes(panel_tags)
        (dest / "list.bin").write_bytes(merged)
        for name in PODS:
            relative = Path("pods/app") / name
            (runtime / relative).parent.mkdir(parents=True, exist_ok=True)
            (runtime / relative).write_bytes(checked(relative))
        binary = runtime / server
        binary.parent.mkdir(parents=True, exist_ok=True)
        binary.write_bytes(checked(Path(platform) / server))
        if platform == "linux":
            binary.chmod(0o755)
        if "notices.zip" in sums:
            pack = root / "game/notices.zip" if platform == "windows" else root / "notices.zip"
            pack.parent.mkdir(exist_ok=True)
            pack.write_bytes(checked("notices.zip"))
            with ZipFile(pack) as archive:
                posts = json.loads(archive.read("notices.json"))["jpOnly"]
                actual = {(p["id"], p["asset"], p["title"]) for p in posts}
                expected = {(1_900_000_000 + r["id"], r["asset"], r["title"]) for r in rules}
                if len(posts) != len(expected) or actual != expected:
                    raise ValueError("the notice pack does not match the summon rules")
            if platform == "windows":
                # The launcher only seeds its private copy on the first run.
                # Linux uses a relative symlink to the top-level pack instead.
                cache = assets / "notices/notices.zip"
                cache.parent.mkdir(parents=True)
                try:
                    cache.hardlink_to(pack)
                except OSError:
                    shutil.copyfile(pack, cache)
        root.rename(output)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--revision", type=Path, required=True, help="Global assets/revisions/0 with list.bin and resources/tag.txt")
    parser.add_argument("--output", type=Path, required=True, help="new staging folder outside the extracted ZIP")
    parser.add_argument("--platform", choices=SERVERS, required=True)
    args = parser.parse_args()
    try:
        stage(HERE, args.revision, args.output, args.platform)
    except (OSError, ValueError, KeyError, TypeError) as err:
        parser.error(str(err))
    print(f"Verified and staged the summon pack for {args.platform} in {args.output}")


if __name__ == "__main__":
    main()
