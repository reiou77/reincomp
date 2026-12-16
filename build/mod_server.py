"""Compile server-only ZIPs into a standalone Bunker host's gameplay settings."""
import argparse
import json
import os
from pathlib import Path
import stat
import sys
import tempfile
import zipfile

sys.path.insert(0, str(Path(__file__).resolve().parent / "native_player"))
import external_mods as library  # noqa: E402
from external_mods import effects  # noqa: E402

# A host can run without a client, master-data rebuild or asset installation.
# Opt new effects in individually after checking the standalone server.
SUPPORTED = frozenset({
    "staminaFree", "unlimitedDailyPlays", "freeSkips", "staminaItemsToGold", "ticketsToGems",
    "shopUnlimited", "lostItemGems", "noDuplicateFourStar", "pityRewards", "storyFriends",
    "rewardMultiplier", "expMultiplier",
})
FIELDS = {"api", "id", "name", "version", "author", "description", "requires", "conflicts",
          "options", "effects", "rules"}


def read_server_pack(path):
    """Read a single bounded manifest. Nothing in the ZIP is executed or extracted."""
    with zipfile.ZipFile(path) as archive:
        if archive.namelist() != ["mod.json"]:
            raise ValueError(f"{path} must contain only mod.json at the ZIP root")
        info = archive.infolist()[0]
        if stat.S_ISLNK(info.external_attr >> 16) or info.file_size > library.MAX_MANIFEST:
            raise ValueError(f"{path} needs a regular mod.json of at most 1 MiB")
        raw = archive.read(info)
    # All accepted fields are platform independent. Use the same validators as the player.
    mod = library.parse(raw, "windows")
    extra = {key for key in mod.__fields_set__ - FIELDS if getattr(mod, key)}
    unsupported = extra | (mod.effects.keys() - SUPPORTED)
    if unsupported:
        raise ValueError(f"{mod.id} needs a player for {', '.join(sorted(unsupported))}")
    return mod


def compile_packs(paths, options=None):
    options = {} if options is None else options
    if not isinstance(options, dict) or not all(isinstance(v, dict) for v in options.values()):
        raise ValueError("Options must map pack IDs to objects of option values")
    selected, records = {}, []
    for path in paths:
        mod = read_server_pack(path)
        if mod.id in selected:
            raise ValueError(f"Duplicate ID {mod.id}")
        for dep in mod.requires:
            if dep not in selected:
                raise ValueError(f"Load {dep} before {mod.id}")
        selected[mod.id] = mod
        picks = options.get(mod.id, {})
        if picks.keys() - mod.options.keys():
            raise ValueError(f"Unknown option for {mod.id}")
        values = mod.settings({}, {**mod.settings({}), **picks})
        records.append(mod.resolve(values, "windows"))
    if not selected:
        raise ValueError("Select at least one pack")
    if options.keys() - selected.keys():
        raise ValueError("Options supplied for an unselected pack")
    for mod in selected.values():
        for other in mod.conflicts:
            if other in selected:
                raise ValueError(f"{mod.id} conflicts with {other}")
    policy, player = effects.plan(records)
    if player or effects.data_settings(policy):
        raise ValueError("This selection requires a player or game data rebuild")
    data = json.dumps(policy, sort_keys=True).encode("utf-8")
    if len(data) > 1 << 20:
        raise ValueError("Combined gameplay rules exceed the server's 1 MiB limit")
    return data


def publish(folder, data, *, replace=False):
    """Publish only the derived file, with no partial writes if validation fails."""
    if folder.is_symlink():
        raise ValueError("Choose a local data directory instead of a link")
    folder.mkdir(parents=True, exist_ok=True)
    dest = folder / effects.SERVER_FILE
    if dest.is_symlink() or (dest.exists() and not dest.is_file()):
        raise ValueError(f"Refusing to replace a link or directory at {dest}")
    if dest.exists() and not replace:
        raise ValueError(f"{dest} already exists. Review the preview before using --replace.")
    with tempfile.TemporaryDirectory(dir=folder) as scratch:
        tmp = Path(scratch) / effects.SERVER_FILE
        tmp.write_bytes(data)
        if replace:
            tmp.replace(dest)
        else:
            os.link(tmp, dest)  # Atomic create-if-absent even with concurrent publishers.
    return dest


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("packs", nargs="+", type=Path, help="server ZIPs in load order")
    parser.add_argument("--options", type=Path, help="JSON file mapping pack IDs to option overrides")
    parser.add_argument("--output", type=Path, help="host data directory. Omit to preview JSON on stdout")
    parser.add_argument("--replace", action="store_true", help="replace an existing external-gameplay.json")
    args = parser.parse_args()
    if args.replace and not args.output:
        parser.error("--replace needs --output")
    try:
        options = {}
        if args.options:
            with args.options.open("rb") as stream:
                raw = stream.read(library.MAX_MANIFEST + 1)
            if len(raw) > library.MAX_MANIFEST:
                raise ValueError("Options exceed 1 MiB")
            options = json.loads(raw)
            if options is None:
                raise ValueError("Options must be a JSON object")
        data = compile_packs(args.packs, options)
        if args.output:
            print(publish(args.output, data, replace=args.replace))
        else:
            print(data.decode("utf-8"))
    except (OSError, ValueError, RuntimeError, zipfile.BadZipFile) as exc:
        parser.error(str(exc))


if __name__ == "__main__":
    main()
