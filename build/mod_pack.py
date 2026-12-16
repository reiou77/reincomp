"""Build one ZIP from a mod folder or check an existing ZIP against the local players."""
import argparse
from hashlib import sha256
from pathlib import Path
import shutil
import sys
import tempfile
import zipfile

sys.path.insert(0, str(Path(__file__).resolve().parent / "native_player"))
from external_mods import install_pack, library, read_pack, regular, stories  # noqa: E402
from external_mods.manifest import PLATFORMS  # noqa: E402


def check(archive, targets=PLATFORMS):
    """Use each real importer in a disposable library. No player data or plugin execution."""
    errors, reports = [], []
    for platform in targets:
        try:
            with tempfile.TemporaryDirectory() as tmp:
                tools = Path(tmp) / "tools"
                tools.mkdir()
                key = install_pack(tools, archive, platform)
                mod, digest, assets = read_pack(library(tools, platform) / key, platform=platform)
                record = mod.resolve(mod.settings({}), platform)
                stories.encode([dict(record, assets=assets)])
                reports.append(f"{platform}  {key} v{mod.version}  {len(assets)} assets  "
                               f"{len(mod.options)} options  {digest[:12]}")
        except (ValueError, OSError, RuntimeError, zipfile.BadZipFile, RecursionError) as exc:
            errors.append(f"{platform}  {exc}")
    if errors:
        raise ValueError("\n".join(reports + errors))
    return reports


def build(folder, output, targets=PLATFORMS):
    """Write only referenced files, in a stable order with reproducible ZIP metadata."""
    files = {"mod.json"}
    for platform in targets:
        mod, _, _ = read_pack(folder, platform=platform)
        files.update(mod.files(platform))
    if output.resolve() in {(folder / name).resolve() for name in files}:
        raise ValueError("The output would overwrite a source file")
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output.parent) as tmp:
        archive = Path(tmp) / "pack.zip"
        with zipfile.ZipFile(archive, "w") as dest:
            for name in sorted(files):
                entry = zipfile.ZipInfo(name)
                entry.create_system = 3
                entry.compress_type = zipfile.ZIP_DEFLATED
                with regular(folder / name).open("rb") as src, dest.open(entry, "w") as sink:
                    shutil.copyfileobj(src, sink)
        reports = check(archive, targets)
        archive.replace(output)
        return reports


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path, help="folder with mod.json or an existing ZIP")
    parser.add_argument("-o", "--output", type=Path, help="ZIP to write when building from a folder")
    parser.add_argument("--target", choices=PLATFORMS, action="append",
                        help="limit to these players (repeatable, defaults to all four)")
    args = parser.parse_args()
    targets = tuple(dict.fromkeys(args.target or PLATFORMS))
    try:
        if args.output:
            if not args.source.is_dir() or args.output.suffix.lower() != ".zip":
                parser.error("Build from a mod folder and specify an output ZIP")
            reports = build(args.source, args.output, targets)
        else:
            if not args.source.is_file():
                parser.error("Supply a ZIP to check, or a mod folder with --output pack.zip")
            reports = check(args.source, targets)
        print("\n".join(reports))
        archive = args.output or args.source
        digest = sha256()
        with archive.open("rb") as stream:
            for block in iter(lambda: stream.read(1024 * 1024), b""):
                digest.update(block)
        print(f"ZIP SHA-256  {digest.hexdigest()}  {archive}")
    except (ValueError, OSError, RuntimeError, zipfile.BadZipFile) as exc:
        parser.exit(1, str(exc) + "\n")


if __name__ == "__main__":
    main()
