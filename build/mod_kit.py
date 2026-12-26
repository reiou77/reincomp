"""Build the offline tools without collecting any installed or local projects."""
import argparse
from pathlib import Path
import re
import tempfile
import zipfile

ROOT = Path(__file__).resolve().parents[1]

CREATE = """# External mod creator kit

Open **Picturebook.html** in a current browser. Start with your artwork or
choose **Open ZIP** to edit a compatible book. It works offline. Save your
work with **Export ZIP**.

Read [Make a walkable picturebook](docs/picturebooks.md) or
[Build your first mod](docs/build-a-mod.md). For other features see
[gameplay](docs/external-gameplay.md), [campaigns](docs/portable-campaigns.md),
[3D fields](docs/portable-fields.md) and [installation](docs/external-mods.md).

Keep your projects in a separate folder. From the extracted kit, use
Python 3.11 or later to build a folder containing your own mod.json.

```sh
python -m pip install "pydantic>=1.10.17,<3" msgpack
python build/mod_pack.py ../my-project -o ../my-project.zip
python build/mod_pack.py ../my-project.zip
```

Import the individual mod ZIP in Bunker. This kit contains only tools,
documentation, tests and the SDK. It excludes games, mods and saves.
Links marked “full checkout” refer to the re[in]comp repository.
"""


def write_zip(path, files):
    with zipfile.ZipFile(path, "w") as archive:
        for name, data in sorted(files.items()):
            item = zipfile.ZipInfo(name)
            item.create_system = 3
            item.external_attr = 0o100644 << 16
            archive.writestr(item, data, compress_type=zipfile.ZIP_DEFLATED)
    with zipfile.ZipFile(path) as archive:
        if archive.testzip() or set(archive.namelist()) != set(files):
            raise ValueError(f"Invalid output archive {path}")


def editor():
    """The source page also runs directly. Inline only its own CSS and scripts."""
    source = ROOT / "build/picturebook"

    def read(name):
        return (source / name).read_text("utf-8")

    doc = read("index.html").replace('<link rel="stylesheet" href="style.css">',
                                     '<style>' + read("style.css") + '</style>')
    for name in ("archive.js", "project.js", "stage.js", "editor.js"):
        tag = f'<script src="{name}"></script>'
        doc = doc.replace(tag, "<script>\n'use strict'\n" + read(name) + "\n</script>")
    if '<script src=' in doc or 'rel="stylesheet"' in doc:
        raise ValueError("Offline editor still references external files")
    return doc


def sources():
    native = "build/native_player/"
    tests = native + "tests/"
    paths = {"LICENSE", "build/mod_kit.py", "build/mod_pack.py", "build/mod_examples.py",
             "build/mod_mesh.py", "build/mod_server.py", "docs/portable-campaigns.md",
             "docs/portable-mods.md", "docs/game-hooks.md", "docs/external-mods.md", "docs/external-gameplay.md",
             "docs/build-a-mod.md", "docs/portable-fields.md", "docs/picturebooks.md",
             "sdk/reincomp_scene.h", "sdk/reincomp_mod.h",
             "host/pad_layout.h",
             "host/field_vm/Cargo.toml", "host/field_vm/Cargo.lock", "host/field_vm/src/lib.rs",
             native + "external_mods/field-notices.txt"}
    paths.update(native + name for name in ("external-mods.js", "external-mods.css", "octo_cache.py",
                 "free-cam-controls.h", "desktop-touch.h", "battle-mouse.h", "external-follow.h",
                 "external-inertia.h", "external-program.h", "external-player.h", "mobile-stories.h"))
    paths.update(tests + name for name in ("test_gameplay_packs.py", "test_mod_mesh.py",
                 "test_mod_server.py", "test_workshop.py", "test_shared_packs.py", "test_external_mods.py",
                 "test_picturebook.py", "test_fields.py", "mod_fixtures.py", "verify_gameplay.py", "mod-story.cpp",
                 "mobile-stories.cpp", "game-hooks.cpp", "game-swap-guest.cpp", "game-pad-guest.cpp", "run_game_hooks.py", "portable-field.cpp", "field-handheld.cpp",
                 "mod-tactics.cpp", "mod-workshop.cpp", "inertia-camera.c", "external-follow.c",
                 "free-cam-controls.cpp", "camera/free_cam_pose.h"))
    paths.update("build/picturebook/" + name for name in
                 ("index.html", "style.css", "archive.js", "project.js", "stage.js", "editor.js"))
    for pattern in ("host/mod_*.h", "host/real_time_*.h", "host/fields/*.h",
                    "sdk/field/*.h", "sdk/field/game_example.cpp", "sdk/field/*.py", native + "external_mods/*.py",
                    native + "external_mods/*.html", native + "external_mods/*.json"):
        paths.update(item.relative_to(ROOT).as_posix() for item in ROOT.glob(pattern))
    result = {"README.md": CREATE}
    for name in sorted(paths):
        path = ROOT / name
        if path.is_symlink() or not path.resolve().is_relative_to(ROOT):
            raise ValueError(f"Linked source file {name}")
        if path.name.lower() == "mod.json":
            raise ValueError(f"Project manifest in creator tools: {name}")
        if path.suffix == ".md":
            def links(match):
                label, relative = match.groups()
                if relative.startswith(("https://", "http://", "#")):
                    return match.group()
                target = (path.parent / relative.split("#", 1)[0]).resolve().relative_to(ROOT).as_posix()
                if target in paths or any(key.startswith(target + "/") for key in paths):
                    return match.group()
                return f"{label} (full checkout, `{target}`)"

            result[name] = re.sub(r"\[([^\]\n]+)\]\(([^)]+)\)", links, path.read_text("utf-8"))
        else:
            result[name] = path.read_bytes()
    return result


def build(output):
    output.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output) as temp:
        folder = Path(temp)
        studio = editor()
        (folder / "Picturebook.html").write_text(studio, encoding="utf-8", newline="\n")
        write_zip(folder / "Gameplay-Creator-Kit.zip", {**sources(), "Picturebook.html": studio})
        for name in ("Gameplay-Creator-Kit.zip", "Picturebook.html"):
            (folder / name).replace(output / name)
    print(f"Creator kit and offline editor in {output}")


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("output", type=Path, help="directory for the tools ZIP and standalone editor")
    build(cli.parse_args().output)
