"""Build a deterministic field ZIP. No player rebuild, code signing or host plugins."""
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
from zipfile import ZIP_DEFLATED, ZipFile, ZipInfo

IMAGE, AUDIO, PANNED, WORLD, RIG, MATERIAL = range(1, 7)


def archive(resources):
    """Each resource is a (kind, bytes) pair. Keys are logical names."""
    result = bytearray(b"RFS1")
    for name, (kind, data) in sorted(resources.items()):
        key = name.encode("ascii")
        result += struct.pack("<I", len(key)) + key + struct.pack("<II", kind, len(data)) + data
    return result


def unpack(data):
    if data[:4] != b"RFS1":
        raise ValueError("Expected a portable field-v1 archive")
    pos, result = 4, {}
    while pos < len(data):
        length, = struct.unpack_from("<I", data, pos)
        name = data[pos + 4:pos + 4 + length].decode("ascii")
        kind, size = struct.unpack_from("<II", data, pos + 4 + length)
        pos += 12 + length
        if pos + size > len(data) or name in result:
            raise ValueError("Incomplete or duplicate resource")
        result[name] = kind, data[pos:pos + size]
        pos += size
    return result


def add_compiler(parser):
    parser.add_argument("--cxx", default="clang++", help="WASI SDK clang++ or a system clang++ with wasm32-wasi")
    parser.add_argument("--sysroot", help="WASI sysroot if needed, as seen by the compiler")
    parser.add_argument("--wsl", help="Run the compiler in this WSL distribution on Windows")


def compile_field(source, work, args):
    source = source.resolve()
    prefix = []
    if args.wsl:
        if sys.platform != "win32":
            raise ValueError("--wsl is for Windows hosts")
        prefix = ["wsl.exe", "-d", args.wsl, "--exec"]
        source = subprocess.check_output([*prefix, "wslpath", "-a", "-u", source], encoding="utf-8").strip()
    flags = ["--sysroot=" + args.sysroot] if args.sysroot else []
    subprocess.run([*prefix, args.cxx, "--target=wasm32-wasi", *flags, "-std=c++17", "-O3",
                    "-fno-exceptions", "-fno-rtti", "-ffp-contract=off", "-Wall", "-Wextra",
                    "-nostartfiles", "-Wl,--no-entry,--export-memory,--strip-all,--initial-memory=16777216,"
                    "--max-memory=16777216,-z,stack-size=524288", source, "-o", "program.wasm"],
                   cwd=work, check=True)
    return (work/"program.wasm").read_bytes()


def system_files(player, ipa, resources, maps):
    from room import make_room
    from shader import make_shader, TARGETS
    # These engine templates are identical for every field in Global 3.7.1.
    # Only this small bridge into Unity uses a fixed asset format and digest.
    for platform in TARGETS:
        resources["material/"+platform] = MATERIAL, make_shader(player, platform, ipa)
    return {path: make_room(player, platform)[0] for platform, path in maps.items()}


def package(target, manifest, resources, program, files):
    stage = json.loads(manifest)["stage"]
    files = {**files, "mod.json": manifest, stage["file"]: archive(resources), stage["program"]: program}
    target.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=target.parent) as staging:
        pending = Path(staging)/"pack.zip"
        with ZipFile(pending, "w") as z:
            for name, data in sorted(files.items()):
                entry = ZipInfo(name)
                entry.create_system = 3
                entry.external_attr = 0o100644 << 16
                z.writestr(entry, data, ZIP_DEFLATED)
        with ZipFile(pending) as z:
            if z.testzip() or set(z.namelist()) != set(files):
                raise ValueError("The packaged field did not verify")
        pending.replace(target)
    print(f"Built {target} ({target.stat().st_size:,} bytes) SHA-256 {hashlib.sha256(target.read_bytes()).hexdigest()}")
