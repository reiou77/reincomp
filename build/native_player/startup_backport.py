"""Stage the shared Startup backport and the desktop battle controls.

Patch the packaged Pod Programs and controller source without changing
the pinned Bunker checkout.
"""
import os
from pathlib import Path
import shutil
import subprocess
import sys

PATCH = Path(__file__).resolve().with_name('bunker-1.17.3-startup.patch')
BATTLE_PATCH = PATCH.with_name('real-time-battle.patch')


def apply(folder, selection, patch=PATCH):
    subprocess.run(['git', '-c', 'core.autocrlf=false', 'apply', '--no-index', selection, patch],
                   cwd=folder, check=True,
                   env={**os.environ, 'GIT_CEILING_DIRECTORIES': str(folder.resolve().parent)})


def stage_controller(mobile, folder):
    source = folder/'controller_actions.c'
    shutil.copyfile(mobile/source.name, source)
    if 'bunker_startup_load(' not in source.read_text(encoding='utf-8'):
        apply(folder, '--include=controller_actions.c')
    if 'DesktopBattleSelection(' not in source.read_text(encoding='utf-8'):
        apply(folder, '--include=controller_actions.c', BATTLE_PATCH)
    return source


if __name__ == '__main__':
    if len(sys.argv) == 3:
        stage_controller(Path(sys.argv[1]), Path(sys.argv[2]))
    else:
        app = Path(sys.argv[1])
        if 'name="skipStartup"' not in (app/'web/templates/mods.html').read_text(encoding='utf-8'):
            apply(app, '--exclude=controller_actions.c')
        if 'name="realTimeBattles"' not in (app/'web/templates/mods.html').read_text(encoding='utf-8'):
            apply(app, '--exclude=controller_actions.c', BATTLE_PATCH)
        # Both the backport and the pinned mobile catalogue predate desktop mouse combat.
        catalogue = app/'bunker_en.json'
        text = catalogue.read_text(encoding='utf-8')
        updated = text.replace(
            'Move with WASD, tap or hold J to attack, dodge with K, switch with Q/E and change target with T.',
            'Move with WASD. Left-click in the arena or press J to attack. Hold to repeat. '
            'Right-click or press K to dodge. Use 1 and 2 for weapon skills and 3 for the ultimate. '
            'Switch with Q/E and change target with T.')
        if updated != text:
            catalogue.write_text(updated, encoding='utf-8')
