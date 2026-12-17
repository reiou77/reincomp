"""Run the pinned Bunker challenge and Mods tests against staged player code.

Pass a prepared --bunker checkout, one or more staged --app directories
(desktop pods/app or the integrated phone Python tree) and original regional
files with --master. The checkout and masters are only read.
"""

import argparse
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
import native_release


def verify(bunker, apps, masters, work):
    tools = work / "android/tools"
    tools.mkdir(parents=True)
    for name in ("test_mods.py", "test_challenges.py", "test_challenges_live.py", "test_master_text_live.py"):
        shutil.copyfile(bunker / "android/tools" / name, tools / name)
    native_release.prepare_challenge_tests(tools)
    server = (bunker / "server").resolve()
    settings = server / "internal/mods/mods.go"
    overlay = native_release.external_gameplay_overlay(server, work)
    target = work / "server/internal/mods/mods.go"
    target.parent.mkdir(parents=True)
    shutil.copyfile(overlay.get(settings, settings), target)
    (work / "inputs").mkdir()
    for app in apps:
        app = app.resolve()
        if not all((app / name).is_file() for name in ("android_challenges.py", "android_mods.py")):
            raise ValueError(f"Missing staged Pod Programs in {app}")
        env = dict(os.environ, PYTHONPATH=os.pathsep.join([str(app), str(app / "tools")]))
        print(f"Checking {app}", flush=True)
        subprocess.run([sys.executable, "-B", "-X", "utf8", tools / "test_mods.py"], env=env, check=True)
        for master in masters:
            print(f"Checking {master}", flush=True)
            shutil.copyfile(master, work / "inputs" / native_release.MASTER)
            for name in ("test_challenges.py", "test_challenges_live.py"):
                subprocess.run([sys.executable, "-B", "-X", "utf8", tools / name], env=env, check=True)
            subprocess.run([sys.executable, "-B", "-X", "utf8", tools / "test_master_text_live.py",
                            "Live.test_with_challenges_each_off_rebuilds_from_the_untouched_copy"], env=env, check=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--bunker", type=Path, required=True)
    parser.add_argument("--app", type=Path, nargs="+", required=True)
    parser.add_argument("--master", type=Path, nargs="+", required=True)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="challenge-qa-") as directory:
        verify(args.bunker, args.app, args.master, Path(directory))
