"""Build a separate desktop resource tree from the reviewed English artwork.

The input is a local Global revision 0 directory. Nothing is written there.
The staged list adds the English type-2 records and updates the one type-4
tag.txt record that tells Unity which images belong on each summon screen.
With --japanese it also adds the rebuilt Japanese summon art that the client
lost (japanese_artwork.json). Requires the ordinary player build's UnityPy
and texture tool dependencies.
"""

import argparse
import base64
import hashlib
import json
from pathlib import Path
import re
import struct
import sys
import tempfile
import zlib

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
from octo_cache import catalog_entries, varint


def uvarint(n):
    if n < 0:
        raise ValueError("negative index field")
    out = bytearray()
    while n >= 128:
        out.append((n & 127) | 128)
        n >>= 7
    out.append(n)
    return bytes(out)


def field(number, value):
    if isinstance(value, int):
        return uvarint(number << 3) + uvarint(value)
    return uvarint(number << 3 | 2) + uvarint(len(value)) + value


def messages(data):
    pos = 0
    while pos < len(data):
        start = pos
        tag, pos = varint(data, pos)
        wire = tag & 7
        if wire == 0:
            value, pos = varint(data, pos)
        else:
            if wire == 2:
                size, pos = varint(data, pos)
            elif wire in (1, 5):
                size = 8 if wire == 1 else 4
            else:
                raise ValueError("unexpected wire type")
            if size > len(data) - pos:
                raise ValueError("truncated index")
            value = data[pos:pos + size]
            pos += size
        yield tag >> 3, value, start, pos


def index(raw):
    names, used, donors = set(), set(), {}
    last, end = 0, None
    for number, data, start, stop in messages(raw):
        if number not in (2, 4):
            continue
        row = {i: value for i, value, *_ in messages(data)}
        used.add(row[11])
        if number == 2:
            if row[1] != last + 1 or (end is not None and end != start):
                raise ValueError("expected the Global index with contiguous bundle IDs")
            last, end = row[1], stop
            names.add(row[3])
            if row[3].startswith(b"ui)gacha)"):
                donors[row[3].decode()] = row
    if not donors:
        raise ValueError("no summon bundles in index")
    return last, end, names, used, donors


def object_key(name, digest, used):
    # Six ASCII characters, unique across both resources and asset bundles.
    for attempt in range(1000):
        value = hashlib.sha256(f"{name}/{digest}/{attempt}".encode()).digest()
        token = base64.urlsafe_b64encode(value)[:6]
        if token.isalnum() and token not in used:
            used.add(token)
            return token
    raise ValueError("cannot allocate an Octo object key")


def bundle_path(name):
    path = Path(*name.split(")"))
    if not re.fullmatch(r"ui\)gacha\)(en|ja)\)(limited|step_up)_[0-9]+\)(banner|mom_banner|title_logo|appeal\)([0-9]{4}|step_up))", name):
        raise ValueError(f"unexpected summon path {name!r}")
    return Path("assetbundle") / path.with_suffix(".assetbundle")


def tasks(review):
    approved = {r["asset"] for r in json.loads((HERE / "japanese.json").read_text(encoding="utf-8"))}
    manifest = json.loads((review / "artwork.json").read_text(encoding="utf-8"))
    if {e["key"] for e in manifest} != approved or len(manifest) != len(approved):
        raise ValueError("artwork and campaign list disagree")
    for e in manifest:
        key = e["key"]
        if not {"banner", "title_logo", "mom_banner"} <= {p["name"] for p in e["parts"]}:
            raise ValueError(f"missing base art for {key}")
        for part in e["parts"]:
            name = f"ui)gacha)en){key})" + part["name"].replace("/", ")")
            relative = bundle_path(name)
            png = review / "Artwork" / relative.relative_to("assetbundle").with_suffix(".png")
            if (png.relative_to(review).as_posix() != part["path"] or
                    hashlib.sha256(png.read_bytes()).hexdigest() != part["sha256"]):
                raise ValueError(f"artwork differs from review for {name}")
            if part["ja"]:
                template = name.replace(")en)", ")ja)")
            else:
                reference = Path(part["official"]).relative_to("Review/Global").with_suffix("")
                template = "ui)gacha)en)" + ")".join(reference.parts)
            yield name, template, png, part


# The Japanese summons whose art the client lost, rebuilt and pinned by hash.
JAPANESE_ARTWORK = HERE / "japanese_artwork.json"


def japanese_tasks(folder):
    """Rebuilt Japanese art: each image must match its pinned hash and size."""
    for e in json.loads(JAPANESE_ARTWORK.read_text(encoding="utf-8")):
        key, template = e["key"], e["template"]
        if not {"banner", "title_logo", "mom_banner"} <= {p["name"] for p in e["parts"]}:
            raise ValueError(f"missing base art for {key}")
        for part in e["parts"]:
            suffix = part["name"].replace("/", ")")
            name, donor = f"ui)gacha)ja){key}){suffix}", f"ui)gacha)ja){template}){suffix}"
            bundle_path(name)
            png = folder / part["path"]
            if (Path(part["path"]).as_posix() != f"{key}/{part['name']}.png" or
                    hashlib.sha256(png.read_bytes()).hexdigest() != part["sha256"]):
                raise ValueError(f"artwork differs from review for {name}")
            yield name, donor, png, part


def pack_bundle(unmasked, name, png, part):
    import UnityPy
    from UnityPy.enums import TextureFormat
    from PIL import Image
    env = UnityPy.load(unmasked)
    bundle = env.file
    files = list(bundle.files.values())
    if len(files) != 2 or len(env.objects) != 3:
        raise ValueError(f"unexpected template structure for {name}")
    serialized = files[0]
    objects = {obj.type.name: obj.read() for obj in env.objects}
    tex, sprite, asset = (objects[k] for k in ("Texture2D", "Sprite", "AssetBundle"))
    size = (part["width"], part["height"])
    if (size != (tex.m_Width, tex.m_Height) or size != (sprite.m_Rect.width, sprite.m_Rect.height)
            or tex.m_MipCount != 1 or sprite.m_AtlasTags or asset.m_Dependencies):
        raise ValueError(f"incompatible sprite geometry for {name}")

    # These images have already been reviewed. Store them as lossless RGBA
    # without resizing, mipmaps or mobile block compression. A new CAB and
    # sprite GUID let donor and translation load in the same Unity session.
    ident = hashlib.sha256(name.encode() + png.read_bytes()).digest()[:16]
    serialized.name = "CAB-" + ident.hex()
    bundle.files = {serialized.name: serialized}
    with Image.open(png) as pic:
        if pic.size != size or pic.mode != "RGBA":
            raise ValueError(f"unexpected PNG format for {name}")
        tex.set_image(pic, target_format=TextureFormat.RGBA32)
    tex.m_Name = sprite.m_Name = name.split(")")[-1]
    tex.save()
    guid, local = sprite.m_RenderDataKey
    sprite.m_RenderDataKey = (type(guid)(*struct.unpack("<IIII", ident)), local)
    sprite.save()
    asset.m_Name = asset.m_AssetBundleName = name
    path = "assets/workspace/" + name.replace(")", "/") + ".png"
    asset.m_Container = [(path, link) for _, link in asset.m_Container]
    asset.save()
    return bundle.save(packer="original")


def verify_bundle(raw, name, png, target):
    import UnityPy
    from PIL import Image
    env = UnityPy.load(raw)
    serialized, = env.file.files.values()
    objects = {obj.type.name: obj.read() for obj in env.objects}
    asset = objects["AssetBundle"]
    path = "assets/workspace/" + name.replace(")", "/") + ".png"
    if (serialized.target_platform != target or asset.m_Name != name or asset.m_AssetBundleName != name
            or len(asset.m_Container) != 2 or any(p != path for p, _ in asset.m_Container)):
        raise ValueError(f"incorrect platform or container for {name}")
    with Image.open(png) as source:
        for key in ("Texture2D", "Sprite"):
            obj = objects[key]
            image = obj.image
            if (obj.m_Name != name.split(")")[-1] or image.size != source.size or
                    image.mode != source.mode or image.tobytes() != source.tobytes()):
                raise ValueError(f"altered {key} pixels in {name} on platform {target}")
    return serialized.name, zlib.crc32(serialized.reader.bytes)

def panel_tags(base, out, resources, report, used, japanese=0):
    """Keep the original tag rows intact, including repeated unrelated tags.

    A basic summon discovers its panels by tag. Providing the 0001 bundle
    alone leaves the panel empty even when Octo resolves its name.
    """
    kind, payload, _, end = next(messages(resources))
    row = {i: value for i, value, *_ in messages(payload)}
    if kind != 4 or row.get(3) != b"tag.txt" or set(row) != {1, 3, 4, 6, 9, 10, 11, 12, 13}:
        raise ValueError("expected tag.txt as the first Global resource")
    original = (base / "resources/tag.txt").read_bytes()
    if (not original.endswith(b"\n") or len(original) != row[4]
            or hashlib.md5(original).hexdigest().encode() != row[10]):
        raise ValueError("tag.txt differs from the Global resource index")
    existing = {line.partition(b",")[0].decode() for line in original.splitlines()}
    panels = {}
    for item in report:
        name = item["name"]
        if ")appeal)" in name:
            tag = name.rsplit(")", 1)[0].replace(")", "/")
            if tag in existing:
                raise ValueError(f"panel tag already present: {tag}")
            panels.setdefault(tag, []).append(name)
    english = [tag for tag in panels if tag.startswith("ui/gacha/en/")]
    if len(english) != 24 or sum(len(panels[t]) for t in english) != 39 or len(panels) != 24 + japanese:
        raise ValueError("expected 39 English panels across 24 summon tags and one tag per Japanese panel")
    extra = "".join(tag + "," + ",".join(sorted(values)) + "\n" for tag, values in sorted(panels.items()))
    data = original + extra.encode("ascii")
    (out / "resources").mkdir(exist_ok=True)
    (out / "resources/tag.txt").write_bytes(data)
    digest = hashlib.md5(data).hexdigest()
    key = object_key("tag.txt", digest, used)
    row.update({4: len(data), 10: digest.encode(), 11: key, 12: 1797292800000000 + int(digest[:9], 16)})
    info = dict(original=hashlib.sha256(original).hexdigest(), merged=hashlib.sha256(data).hexdigest(),
                append=extra, bytes=len(data), md5=digest, key=key.decode(), recordBytes=end)
    return field(4, b"".join(field(k, v) for k, v in row.items())), info


def build(base, review, out, tools, japanese=None):
    """Prepare and validate the complete desktop overlay before publishing it."""
    sys.path.insert(0, str(tools))
    from extract_names import decrypt_text_bundle, string_to_mask_bytes
    from desktop_bundles import convert_bundle, WINDOWS64, LINUX64
    raw = (base / "list.bin").read_bytes()
    last, end, names, used, donors = index(raw)
    delta = bytearray()
    report, cabs = [], set()
    work = list(tasks(review))
    if japanese is not None:
        work += list(japanese_tasks(japanese))
    for i, (name, template, png, part) in enumerate(work, 1):
        relative = bundle_path(name)
        if name.encode() in names or (base / relative).exists():
            raise ValueError(f"the revision already has an asset for {name}")
        names.add(name.encode())
        source = (base / bundle_path(template)).read_bytes()
        donor = donors[template]
        if len(source) != donor[4] or hashlib.md5(source).hexdigest().encode() != donor[10]:
            raise ValueError(f"template does not match its index for {template}")
        unity = pack_bundle(decrypt_text_bundle(source, template), name, png, part)
        # Use the same short header representation as the local Octo library.
        mask = string_to_mask_bytes(name)
        data = bytearray(unity)
        data[0] = 0x31
        for pos in range(1, min(len(data), 256)):
            data[pos] ^= mask[pos % len(mask)]
        dest = out / relative
        dest.parent.mkdir(exist_ok=True, parents=True)
        dest.write_bytes(data)
        stage = decrypt_text_bundle(dest.read_bytes(), name)
        cab, crc = verify_bundle(stage, name, png, 13)
        if cab in cabs or stage != unity:
            raise ValueError(f"duplicate CAB or damaged bytes for {name}")
        cabs.add(cab)
        for platform in (WINDOWS64, LINUX64):
            desktop = convert_bundle(stage, crc, target=platform)
            verify_bundle(desktop, name, png, platform)
        digest = hashlib.md5(data).hexdigest()
        key = object_key(name, digest, used)
        # Field 12 is a cache generation, separate from campaign dates. Make
        # it repeatable for identical artwork and unique to the local build.
        generation = 1797292800000000 + int(digest[:9], 16)
        fields = {1: last+i, 3: name.encode(), 4: len(data), 5: crc, 6: donor[6],
                  9: donor[9], 10: digest.encode(), 11: key, 12: generation, 13: donor[13]}
        delta.extend(field(2, b"".join(field(k, v) for k, v in fields.items())))
        report.append(dict(name=name, id=last+i, source=template, cab=cab, key=key.decode(),
                           bytes=len(data), crc=crc, md5=digest, png=part["sha256"]))
    jp = [r["name"] for r in report if ")ja)" in r["name"]]
    if len(report) - len(jp) != 117:
        raise ValueError("expected 78 base images and 39 panels")
    jp_panels = len({n.rsplit(")", 1)[0] for n in jp if ")appeal)" in n})
    tag_record, tags = panel_tags(base, out, raw[end:], report, used, jp_panels)
    delta.extend(tag_record)
    merged = raw[:end] + delta + raw[end + tags["recordBytes"]:]
    paths = set()
    for relative, cache, digest in catalog_entries(delta):
        if cache in paths or hashlib.md5((out / relative).read_bytes()).hexdigest() != digest:
            raise ValueError(f"invalid cache entry {relative}")
        paths.add(cache)
    if len(paths) != len(report) + 1:
        raise ValueError("missing desktop cache paths")
    (out / "list.bin").write_bytes(merged)
    (out / "summons-index.bin").write_bytes(delta)
    info = dict(original=hashlib.sha256(raw).hexdigest(), insertAt=end, extraBytes=len(delta),
                merged=hashlib.sha256(merged).hexdigest(), tags=tags, entries=report, japanese=jp)
    (out / "summons-index.json").write_text(json.dumps(info, indent=2) + "\n", encoding="utf-8")
    print(f"Validated {len(report)} bundles ({len(jp)} Japanese) as Unity sprites on Android, Windows and Linux.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--revision", type=Path, required=True, help="Global assets/revisions/0")
    parser.add_argument("--artwork", type=Path, required=True, help="folder containing artwork.json")
    parser.add_argument("--tools", type=Path, required=True, help="prepared Bunker app/tools")
    parser.add_argument("--japanese", type=Path, help="folder of the rebuilt Japanese art (japanese_artwork.json)")
    parser.add_argument("--output", type=Path, required=True, help="new staging directory")
    args = parser.parse_args()
    base, review, out = (p.resolve() for p in (args.revision, args.artwork, args.output))
    japanese = args.japanese.resolve() if args.japanese else None
    if out.exists() or any(out.is_relative_to(p) for p in (base, review, japanese) if p):
        parser.error("choose a new staging directory outside the inputs")
    out.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=out.parent) as scratch:
        staged = Path(scratch) / "revision"
        staged.mkdir()
        build(base, review, staged, args.tools.resolve(), japanese)
        staged.rename(out)


if __name__ == "__main__":
    main()
