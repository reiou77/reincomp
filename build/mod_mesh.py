"""Convert a Wavefront OBJ into portable campaign model parts, optionally in a manifest."""
import argparse
import json
import math
from pathlib import Path
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parent / "native_player"))
from external_mods import parse  # noqa: E402
from external_mods.manifest import filename  # noqa: E402
from external_mods.workshop import Part  # noqa: E402


def lines(path):
    if path.stat().st_size > 16 * 1024 * 1024:
        raise ValueError(f"{path.name} exceeds 16 MiB")
    with path.open(encoding="utf-8-sig") as src:
        for number, raw in enumerate(src, 1):
            words = raw.partition("#")[0].split()
            if words:
                yield f"{path.name} line {number}", words[0], words[1:]


def numbers(words, count, where):
    if len(words) != count:
        raise ValueError(f"{where} needs {count} coordinates")
    try:
        values = tuple(map(float, words))
    except ValueError as e:
        raise ValueError(f"{where} contains a non-numeric coordinate") from e
    if not all(map(math.isfinite, values)):
        raise ValueError(f"{where} contains a non-finite value")
    return values


def palette(path):
    materials = {}
    if path is None:
        return materials
    current = None
    for where, key, args in lines(path):
        if key == "newmtl":
            name = " ".join(args)
            if not name or name in materials:
                raise ValueError(f"{where} needs a unique material name")
            current = materials[name] = {}
        elif key in ("Kd", "map_Kd"):
            if current is None:
                raise ValueError(f"{where} needs a preceding newmtl")
            if key == "Kd":
                rgb = numbers(args, 3, where)
                if min(rgb) < 0 or max(rgb) > 1:
                    raise ValueError(f"{where} needs RGB values between 0 and 1")
                current["color"] = "#" + "".join(f"{int(c * 255 + .5):02x}" for c in rgb)
            elif len(args) == 1:
                current["texture"] = filename(args[0], (".png",))
            else:
                raise ValueError(f"{where} needs a single pack-relative PNG filename")
    return materials


def triangles(points, where):
    """Ear clipping on the dominant plane, preserving the original winding."""
    count = len(points)
    if not 3 <= count <= 128 or len(set(points)) != count:
        raise ValueError(f"{where} needs 3 to 128 distinct corners")
    # Newell's method also works if the first three corners are collinear.
    normal = [0.0] * 3
    for a, b in zip(points, points[1:] + points[:1]):
        for i in range(3):
            j, k = (i + 1) % 3, (i + 2) % 3
            normal[i] += (a[j] - b[j]) * (a[k] + b[k])
    axis = max(range(3), key=lambda i: abs(normal[i]))
    if abs(normal[axis]) < 1e-10:
        raise ValueError(f"{where} is degenerate")
    sign = 1 if normal[axis] > 0 else -1
    uv = [(p[(axis + 1) % 3], p[(axis + 2) % 3]) for p in points]

    def cross(i, j, k):
        (a, b), (c, d), (e, f) = uv[i], uv[j], uv[k]
        return sign * ((c - a) * (f - b) - (d - b) * (e - a))

    corners = list(range(count))
    while len(corners) >= 3:
        for slot, j in enumerate(corners):
            i, k = corners[slot - 1], corners[(slot + 1) % len(corners)]
            if cross(i, j, k) <= 1e-10:
                continue
            if any(min(cross(i, j, v), cross(j, k, v), cross(k, i, v)) >= -1e-10
                   for v in corners if v not in (i, j, k)):
                continue
            yield i, j, k
            corners.pop(slot)
            break
        else:
            raise ValueError(f"{where} needs a simple polygon. Triangulate it in the editor.")


def convert(source, materials=None, scale=1.0, up="y", color="#ffffff", texture=None):
    """Read only explicitly named files. An OBJ's mtllib is never followed."""
    if not math.isfinite(scale) or scale <= 0 or up not in ("y", "z"):
        raise ValueError("Use a positive scale and Y or Z up")
    if texture:
        filename(texture, (".png",))
    library = palette(materials)
    material = ""
    positions, coords, parts = [], [], []
    groups = {}
    total = 0

    for where, key, args in lines(source):
        if key == "v":
            x, y, z = numbers(args, 3, where)
            point = (x, y, z) if up == "y" else (x, z, -y)
            vertex = tuple(round(v * scale, 7) for v in point)
            if any(abs(v) > 1000 for v in vertex):
                raise ValueError(f"{where} needs a smaller scale")
            positions.append(vertex)
        elif key == "vt":
            coords.append(numbers(args[:2], 2, where))
        elif key == "usemtl":
            material = " ".join(args)
            if materials and material not in library:
                raise ValueError(f"{where} references an unknown material {material}")
        elif key == "f":
            attributes = library.get(material, {})
            image = texture or attributes.get("texture")

            def index(text, size):
                try:
                    i = int(text)
                except ValueError as err:
                    raise ValueError(f"{where} has a missing or invalid index") from err
                if not i or abs(i) > size:
                    raise ValueError(f"{where} references a vertex or UV outside the mesh")
                return size + i if i < 0 else i - 1

            refs = []
            for corner in args:
                items = corner.split("/")
                if len(items) > 3:
                    raise ValueError(f"{where} contains an invalid corner")
                v = index(items[0], len(positions))
                uv = index(items[1] if len(items) > 1 else "", len(coords)) if image else None
                refs.append((v, uv))
            for tri in triangles([positions[v] for v, _ in refs], where):
                total += 1
                if total > 60000:
                    raise ValueError(f"{where} exceeds the 60,000-triangle level limit")
                part, mapping = groups.get(material, (None, {}))
                vertices = [refs[i] for i in tri]
                if (part is None or len(part["faces"]) == 12000 or
                        len(mapping) + sum(v not in mapping for v in vertices) > 8192):
                    part = dict(shape="mesh", color=attributes.get("color", color), vertices=[], faces=[])
                    if image:
                        part.update(texture=image, uv=[])
                    parts.append(part)
                    if len(parts) > 256:
                        raise ValueError(f"{where} exceeds the 256-part model limit")
                    mapping = {}
                    groups[material] = part, mapping
                for v, uv in vertices:
                    # Split seams when one position has several texture coordinates.
                    if (v, uv) not in mapping:
                        mapping[v, uv] = len(mapping)
                        part["vertices"].append(positions[v])
                        if image:
                            part["uv"].append(coords[uv])
                part["faces"].append([mapping[v] for v in vertices])

    if not parts:
        raise ValueError("No mesh faces in this OBJ")
    if len({p["texture"] for p in parts if "texture" in p}) > 32:
        raise ValueError("A campaign can use up to 32 model textures")
    for part in parts:
        Part(**part).validate_shape()
    return parts


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("source", type=Path)
    cli.add_argument("-m", "--materials", type=Path, help="explicit MTL with Kd colors and optional map_Kd PNGs")
    cli.add_argument("--up", choices=("y", "z"), default="y")
    cli.add_argument("--scale", type=float, default=1)
    cli.add_argument("--color", default="#ffffff", help="fallback #RRGGBB tint")
    cli.add_argument("--texture", help="use this PNG filename for all parts")
    cli.add_argument("--manifest", type=Path, help="a campaign mod.json to populate")
    cli.add_argument("--model", help="model ID to assign in the supplied manifest")
    cli.add_argument("-o", "--output", type=Path, help="JSON destination, default stdout")
    args = cli.parse_args()
    if bool(args.manifest) != bool(args.model):
        cli.error("Supply --manifest and --model together")
    try:
        parts = convert(args.source, args.materials, args.scale, args.up, args.color, args.texture)
        result = parts
        if args.manifest:
            result = json.loads(args.manifest.read_bytes())
            result["campaign"].setdefault("models", {})[args.model] = parts
        data = json.dumps(result, separators=(",", ":"), ensure_ascii=False) + "\n"
        if args.manifest:
            parse(data.encode(), "windows")
        if args.output:
            if args.output.resolve() == args.source.resolve() or (
                    args.materials and args.output.resolve() == args.materials.resolve()):
                raise ValueError("Choose an output separate from the OBJ and MTL files")
            args.output.parent.mkdir(exist_ok=True, parents=True)
            with tempfile.TemporaryDirectory(dir=args.output.parent) as folder:
                tmp = Path(folder) / "model.json"
                tmp.write_bytes(data.encode())
                tmp.replace(args.output)
        else:
            sys.stdout.buffer.write(data.encode())
        print(f'{len(parts)} parts, {sum(len(p["faces"]) for p in parts)} triangles', file=sys.stderr)
    except (KeyError, TypeError, ValueError, OSError) as e:
        cli.error(str(e))


if __name__ == "__main__":
    main()
