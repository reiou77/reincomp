"""Prepare the Unity player for the native Linux browser download.

    python3 web_launch.py prepare-player ROOT

The launcher in the runtime starts the server, Bunker and the game, and runs this
for the one step that is Python's.
"""
import os
from pathlib import Path
import shutil
import sys
import tempfile

RUNTIME = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(Path(__file__).resolve().parent))


def prepare_player(root, state):
    player = state / ("player-" + RUNTIME.name)
    if player.is_dir():
        return player
    from package_assets import stage
    print("Preparing the Linux game data from your APK…", flush=True)
    with tempfile.TemporaryDirectory(dir=state) as tmp:
        work = Path(tmp)
        stage(root / "game.apk", work, (root / "global-metadata.dat").read_bytes(),
              linux=True, japanese=state.name == ".reincomp-jp")
        data = work / "Reincarnation_Data"
        for src in (RUNTIME / "Reincarnation_Data").rglob("*"):
            if src.is_file():
                dst = data / src.relative_to(RUNTIME / "Reincarnation_Data")
                dst.parent.mkdir(parents=True, exist_ok=True)
                dst.unlink(missing_ok=True)
                os.link(src, dst)
        for name in ("Reincarnation.x86_64", "UnityPlayer.so", "GameAssembly.so"):
            os.link(RUNTIME / name, work / name)
        (work / "tools").symlink_to(RUNTIME / "tools", target_is_directory=True)
        shutil.rmtree(work / "data")  # Temporary APK extraction made by stage().
        work.rename(player)
    return player


if __name__ == "__main__":
    if sys.argv[1:2] != ["prepare-player"] or len(sys.argv) not in (3, 4):
        sys.exit(__doc__)
    try:
        install = Path(sys.argv[2])
        state = sys.argv[3] if len(sys.argv) == 4 else ".reincomp"
        if state not in (".reincomp", ".reincomp-jp"):
            raise ValueError("Unexpected player state folder")
        prepare_player(install, install / state)
    except (OSError, ValueError, RuntimeError) as error:
        sys.exit(str(error))
