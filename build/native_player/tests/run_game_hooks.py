"""Build the sample with Clang and optionally exercise a real interpreter."""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "build"))
import mod_pack
from external_mods import game, read_pack
from mod_fixtures import pixel


def generate(parent, fixture, legacy=False, swap=False, pad=0):
    """legacy builds the guest for the RGH1 frame, as packs made before "abi": 2.
    swap builds the actor swap test guest, which has no actor filter.
    pad builds the controller test guest for "abi": 3 or 4, which shows the controller it was given."""
    name = f"pad{pad}" if pad else "swap" if swap else ("fixture" if fixture else "field-controls") + ("-v1" if legacy else "")
    source = parent / name
    source.mkdir()
    program = dict(file="controls.wasm")
    if not legacy:
        program.update(abi=pad or 2)
    if fixture:
        program.update(actor="hero", animations=[dict(clip="wave", state="idle")],
                       costumes=[dict(parts=[dict(source="body", target="coat")])])
        if not legacy:
            # A pack made before "abi": 2 has neither overlay images nor pack clips. Here the
            # second clip comes from the pack's own bundle, for the Windows encode below.
            program.update(images=["badge.png"], clipBundle=dict(windows="clips.bundle"))
            program["animations"].append(dict(clip="dash", state="run", pack=True))
            (source / "badge.png").write_bytes(pixel(7))
            (source / "clips.bundle").write_bytes(b"UnityFS\0test clips")
    spec = dict(api=1, id=name, name="Field controls", author="Bunker", version="1", gameProgram=program)
    (source / "mod.json").write_text(json.dumps(spec), encoding="utf-8")
    subprocess.run(["clang++", "--target=wasm32", "-std=c++17", "-ffreestanding", "-fno-exceptions",
                    "-fno-rtti", "-nostdlib", "-O2", *([] if fixture else ["-DCONTROLS_ONLY"]),
                    *(["-DREINCOMP_GAME_V1"] if legacy else []),
                    "-Wl,--no-entry,--export=field,--export-memory,--max-memory=1048576,--strip-all",
                    *([f"-DREINCOMP_GAME_V{pad}", "-mbulk-memory"] if pad else []),
                    Path(__file__).with_name("game-pad-guest.cpp" if pad else "game-swap-guest.cpp") if swap or pad
                    else ROOT / "sdk/field/game_example.cpp",
                    "-o", source / program["file"]], check=True)
    archive = parent / (name + ".zip")
    print(*mod_pack.build(source, archive), sep="\n", flush=True)
    mod, _, assets = read_pack(source, parent, platform="windows")
    active = dict(mod.resolve(mod.settings({}), "windows"), assets=assets)
    (source / game.FILE).write_bytes(game.encode([active], parent))
    return source


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("--sample", type=Path, help="write the movement and overlay ZIP")
    cli.add_argument("--vm", type=Path, help="run native tests using a built libreincomp_field.a")
    args = cli.parse_args()
    if not (args.sample or args.vm):
        cli.error("Choose --sample, --vm or both")
    with tempfile.TemporaryDirectory() as folder:
        work = Path(folder)
        sample = generate(work, False)
        if args.sample:
            shutil.copyfile(sample.with_suffix(".zip"), args.sample)
        if args.vm:
            fixture = generate(work, True)
            legacy = generate(work, True, legacy=True)
            swap = generate(work, False, swap=True)
            pad = generate(work, False, pad=3)
            layout = generate(work, False, pad=4)
            exe = work / ("test.exe" if os.name == "nt" else "test")
            libraries = (["-static", "-lbcrypt", "-lws2_32", "-luserenv", "-lntdll", "-lsynchronization"]
                         if os.name == "nt" else ["-lpthread", "-lm", "-ldl"])
            for defines in ([], ["-DREINCOMP_MOBILE_STORIES", "-DREINCOMP_FIELD_VM"]):
                subprocess.run([os.environ.get("CXX", "g++"), "-std=c++17", "-O1", *defines,
                                "-I" + str(ROOT / "host"), Path(__file__).with_name("game-hooks.cpp"),
                                args.vm, *libraries, "-o", exe], check=True)
                subprocess.run([exe, fixture, sample, legacy, swap, pad, layout], check=True)


if __name__ == "__main__":
    main()
