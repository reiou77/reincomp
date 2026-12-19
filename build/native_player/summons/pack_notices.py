"""Add opt-in Global summon articles to the pinned Bunker notice pack."""

import argparse
import hashlib
import functools
import io
import json
from pathlib import Path
import re
import sys
import tempfile
from zipfile import ZipFile, ZipInfo, ZIP_DEFLATED

from PIL import Image

from notice_articles import Articles
from pack_artwork import HERE, tasks
from octo_cache import catalog_entries

sys.path.insert(0, str(HERE.parents[1]))
from portable_inputs import digest

# Must match japaneseInfoBase in details.go. The server only exposes these
# IDs for selected Global campaigns. Historical notices have their own IDs.
INFO_BASE = 1_900_000_000
# Bunker's notice pack 8 as its releases synced it. Pack 9, which builds now
# fetch, is this pack with the articles added (it already has a jpOnly section).
BASE = ('bunker-notices-306a4695f28b.zip', '306a4695f28bf30b0dba2bdd3516d23051f18474ddfd52bd994d328730ef278d')


def articles(review, revision, tools, names, catalog, archive):
    sys.path.insert(0, str(tools))
    import UnityPy
    from extract_names import KIND_CONFIG, decrypt_text_bundle, load_bundle_entries

    def store(image):
        out = io.BytesIO()
        image.save(out, "WEBP", lossless=True, exact=True, method=4)
        data = out.getvalue()
        sha = hashlib.sha256(data).hexdigest()
        images[f"img/{sha}.webp"] = data
        return sha

    checksums = {path: md5 for path, _, md5 in catalog_entries((revision / "list.bin").read_bytes())
                 if path.name.endswith("_standard.assetbundle") or path.name.startswith("event_banner_")}

    @functools.cache
    def icon(key):
        if re.fullmatch(r"(attribute|weapon)_icon_[1-6]", key):
            with Image.open(io.BytesIO(archive.read(f"web/images/common/icon/{key}.png"))) as badge:
                return store(badge)
        path = Path("assetbundle", *key.split(")")).with_suffix(".assetbundle")
        data = (revision / path).read_bytes()
        if hashlib.md5(data).hexdigest() != checksums[path]:
            raise ValueError(f"icon differs from the Global index for {key}")
        bundle = UnityPy.load(decrypt_text_bundle(data, key))
        sprite, = [obj.read() for obj in bundle.objects if obj.type.name == "Sprite"]
        if sprite.m_Name != path.stem:
            raise ValueError(f"wrong icon for {key}")
        if path.name.startswith("event_banner_") and sprite.image.size != (402, 490):
            raise ValueError(f"unexpected quest banner size for {key}")
        return store(sprite.image)

    descriptions = load_bundle_entries(revision / "assetbundle/text/en", "ability")
    for kind in ("materials", "consumables"):
        config = KIND_CONFIG[kind]
        descriptions.update(load_bundle_entries(revision / "assetbundle/text/en",
                                               config["bundle_key"], config.get("bundle_dirs")))
    writer = Articles(names, catalog, icon, descriptions, archive.namelist())
    rules = json.loads((HERE / "japanese.json").read_bytes())
    images, artwork = {}, {}
    for name, _, path, part in tasks(review):
        asset, key = name.split(")")[3], part["name"]
        if key == "banner":
            size = (234, 118)
        elif key == "title_logo":
            size = (465, 110)
        elif key == "mom_banner":
            size = (512, 512)
        elif key.startswith("appeal/"):
            size = (700, 370)
        else:
            continue
        with Image.open(path) as image:
            if image.size != size:
                raise ValueError(f"unexpected size for {name}")
            sha = store(image)
        parts = artwork.setdefault(asset, {})
        if key in parts:
            raise ValueError(f"duplicate artwork for {name}")
        parts[key] = sha

    posts = []
    for rule in rules:
        asset = rule["asset"]
        parts = artwork[asset]
        thumb = parts.pop("banner")
        body = writer.render(rule, parts)
        posts.append(dict(id=INFO_BASE + rule["id"], type=3, asset=asset,
                          title=rule["title"], thumb=thumb, body=body))
    if len({p["id"] for p in posts}) != len(posts):
        raise ValueError("duplicate notice ID")
    return posts, images


def build(base, review, output, revision, tools, names, catalog):
    if output.exists() or base.resolve() == output.resolve():
        raise ValueError("choose a new output file to keep the base archive intact")
    if digest(base) != BASE[1]:
        raise ValueError(f"expected {BASE[0]} as the base notice pack")
    with ZipFile(base) as source:
        posts, images = articles(review, revision, tools, names, catalog, source)
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output.parent) as scratch:
        name = Path(scratch) / "notices.zip"
        with ZipFile(base) as source, ZipFile(name, "w") as target:
            members = set(source.namelist())
            for post in posts:
                refs = set(re.findall(r"img/[a-z0-9_]+\.webp", post["body"]))
                refs.add(f'img/{post["thumb"]}.webp')
                missing = refs - members - images.keys()
                if missing:
                    raise ValueError(f"missing images for {post['asset']}: {sorted(missing)}")
            index = json.loads(source.read("notices.json"))
            original = {n["id"] for n in index["notices"]} | set(index["gacha"].values())
            if (index["version"] != 1 or "jpOnly" in index or
                    original.intersection(n["id"] for n in posts)):
                raise ValueError("incompatible notice catalog")
            # Existing readers ignore this section. Do not change the
            # historical gacha mappings, including 70, 85 and 160.
            index["jpOnly"] = posts
            for item in source.infolist():
                if item.filename == "notices.json":
                    data = json.dumps(index, ensure_ascii=False, separators=(",", ":")).encode()
                    target.writestr(ZipInfo(item.filename, item.date_time), data, ZIP_DEFLATED)
                else:
                    target.writestr(item, source.read(item))
            for key, data in sorted(images.items()):
                if key in members:
                    if source.read(key) != data:
                        raise ValueError(f"notice image collision at {key}")
                else:
                    target.writestr(ZipInfo(key), data)
        with ZipFile(name) as result:
            if result.testzip() is not None or json.loads(result.read("notices.json")) != index:
                raise ValueError("failed to verify the new notice pack")
        name.rename(output)
    print(f'{len(original)} original IDs, {len(posts)} JP only notices, {len(images)} images')
    print(f"{digest(output)}  {output}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--base", type=Path, required=True, help=BASE[0])
    parser.add_argument("--artwork", type=Path, required=True, help="review folder with artwork.json")
    parser.add_argument("--output", type=Path, required=True, help="new notices.zip")
    parser.add_argument("--revision", type=Path, required=True, help="original Global assets/revisions/0")
    parser.add_argument("--tools", type=Path, required=True, help="Pod Programs app/tools")
    parser.add_argument("--names", type=Path, required=True, help="Global pods/names directory")
    parser.add_argument("--catalog", type=Path, required=True, help="Global server summon-details.json")
    args = parser.parse_args()
    build(args.base, args.artwork, args.output, args.revision, args.tools, args.names, args.catalog)
