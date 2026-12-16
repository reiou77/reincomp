"""Serve Bunker's editors and Archive for the desktop player."""
import hmac
import json
import logging
import os
from pathlib import Path
import re
import subprocess
import sys
import threading
import time
from urllib.request import Request as HTTPRequest, urlopen

import anyio
import android_archive
import android_runtime
import desktop_runtime
from fastapi import Request
from fastapi.responses import JSONResponse, RedirectResponse, PlainTextResponse
from starlette.concurrency import run_in_threadpool

sys.path.insert(0, str(Path(__file__).resolve().parent))
import desktop_display
from external_mods import pages as external_mods


def new_design(data):
    """Read on each page visit, including after a switch during play."""
    try:
        settings = json.loads((data / 'launcher.json').read_bytes())
    except (OSError, ValueError):
        return True
    # Match readLauncherPreferences on new installs and older settings files.
    return not isinstance(settings, dict) or settings.get('newDesign') is not False


# Same positive list as ArchiveLinks.java and LunarTools.m. Treat the full
# path and encoded query as one destination so a record lookup survives.
ARCHIVE_LINK = re.compile(
    r"/schedule/(?:summon|event|shop)/[0-9]+|/(?:costume|companion)/[a-z0-9_]+"
    r"|/characters/[0-9]+|/characters\?tab=companions|/story/main/[0-9]+/[0-9]+|/story/(?:eid|lid|cid|vid|sid)/[a-zA-Z0-9_]+"
    r"|/image\?path=ui(?:/|%2[Ff])photo_gallery(?:/|%2[Ff])original(?:/|%2[Ff])photo[0-9]{7}\.assetbundle"
    r"|/records\?tab=(?:weapons|memoirs|debris|reports|archives)&q=[A-Za-z0-9%._~-]+|/search\?q=[A-Za-z0-9%._~-]+"
    r"|/schedule\?tab=(?:summons|events(?:&group=(?:Record|Variation|Special))?|shops|other&group=(?:arena|pass|hunt|campaigns|login|fortune|comeback))"
    r"|/records\?tab=(?:weapons|memoirs|debris|reports|archives)|/(?:characters|story|schedule|records|music|gallery|movies)|/"
)


def archive_path(path, query):
    if "%" in path or "?" in path or "#" in path:
        return None
    destination = "/" + path + ("?" + query if query else "")
    return destination if ARCHIVE_LINK.fullmatch(destination) else None


def install_player_restart(control):
    """Keep the authenticated editor alive across changes that close the game on Android."""
    original_guard = android_runtime.install_game_guard
    def player(action):
        request = HTTPRequest(control + '/' + action, data=b'',
                              headers={'X-Bunker-Token': os.environ['BUNKER_CONTROL_TOKEN']})
        with urlopen(request, timeout=50) as response:
            if response.status != 204:
                raise OSError('Unexpected response from the game launcher')

    def install(app, live, close):
        original_guard(app, live, close)
        # Bunker's session and Origin checks wrap the guard. Buffer the form
        # before closing WebView2, which may disconnect its HTTP client.
        @app.middleware('http')
        async def calendar_restart(request, call_next):
            if request.method != 'POST' or request.url.path not in android_runtime.CLOSES:
                return await call_next(request)
            await request.body()
            with anyio.CancelScope(shield=True):
                paused = False
                try:
                    await run_in_threadpool(player, 'stop')
                    error = await run_in_threadpool(desktop_runtime._result, '/pause')
                    if error:
                        raise OSError(error)
                    paused = True
                    # The stock editor sees the paused server and applies the
                    # same calendar handler it uses when the game is closed.
                    return await call_next(request)
                except OSError as error:
                    logging.error('Bunker calendar change failed: %s', error)
                    return JSONResponse({'ok': False, 'error': str(error)}, status_code=503)
                finally:
                    try:
                        if paused:
                            error = await run_in_threadpool(desktop_runtime._result, '/resume?title=0')
                            if error:
                                logging.error('Bunker server could not resume: %s', error)
                    finally:
                        await run_in_threadpool(player, 'start')
    android_runtime.install_game_guard = install


def main():
    def argument(name):
        return Path(sys.argv[sys.argv.index(name)+1]).resolve()
    assets, data = argument('--assets'), argument('--data').parent
    helper = Path(__file__).with_name('archive-media.exe' if os.name == 'nt' else 'archive-media')
    def convert(action, *args):
        result = subprocess.run([helper, action, *map(str, args)], capture_output=True,
                                creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))
        return result.stderr.decode(errors='replace') if result.returncode else ''
    converters = {action: (lambda *args, name=action: convert(name, *args))
                  for action in ('decode', 'sound', 'model', 'motion', 'scenario')}
    # Deck Builder asks the Archive for its native converters when serving art.
    android_archive.android_converters = lambda: converters
    archive_root = data/'archive'
    archive_root.mkdir(exist_ok=True)
    # Archive looks under <data>/tools on Android. The desktop editors keep their
    # original master in --tools, including when the user has patched the live copy.
    editor_master = argument('--tools')/'patcher/origin.bin.e'
    upstream_original = android_archive.original_master
    def original_master(asset_root, archive_root):
        return (editor_master, True) if editor_master.is_file() else upstream_original(asset_root, archive_root)
    android_archive.original_master = original_master
    programs_url = ""
    create_archive = android_archive.create_app
    def archive_with_preference(*args, **kwargs):
        app = create_archive(*args, **kwargs)
        app.state.summon_list = argument('--data')/'summon-list.json'
        app.state.programs_url = programs_url
        app.state.new_design = lambda: new_design(data)
        return app
    android_archive.create_app = archive_with_preference
    lock = threading.Lock()
    def archive():
        with lock:
            android_archive.build_index(str(assets), str(archive_root), converters['scenario'])
            return json.loads(android_archive.start(str(assets), str(archive_root), converters))
    if control := os.environ.get('REINCOMP_PLAYER_CONTROL'):
        install_player_restart(control)
    original = android_runtime.create_app
    def app_with_archive(token, origin):
        nonlocal programs_url
        programs_url = origin + '/'
        desktop_display.install(os.environ.get('REINCOMP_PLAYER_CONTROL'), os.environ.get('BUNKER_CONTROL_TOKEN', ''))
        app = original(token, origin)
        external_mods.install(app, argument('--tools'))
        app.state.new_design = lambda: new_design(data)
        # This player has the controller's direct buttons and their keys: Pod Programs shows its Controller page.
        app.state.desktop_controller = 'windows'
        # This player flies the camera (Bunker's free_cam.c, desktop-input.h): Pod Programs > Mods offers the switch.
        app.state.free_camera = True
        app.state.real_time_battles = "desktop"
        @app.get('/bunker/archive')
        @app.get('/bunker/archive/{path:path}')
        async def open_archive(request: Request, path: str = ''):
            if request.headers.get('host') != origin.split('//', 1)[1] or not hmac.compare_digest(request.cookies.get('lunar_tools',''), token):
                return PlainTextResponse('Forbidden', status_code=403)
            destination = archive_path(path, request.url.query)
            if destination is None:
                return PlainTextResponse('Unknown Archive link', status_code=404)
            session = await run_in_threadpool(archive)
            response = RedirectResponse(session['url']+destination)
            response.set_cookie('lunar_archive', session['token'], httponly=True, samesite='strict')
            return response
        return app
    android_runtime.create_app = app_with_archive
    prepare = android_runtime.prepare_data
    catalog = argument('--tools')/'masterdata'
    def prepare_catalog():
        for attempt in range(3):
            try:
                return prepare()
            except PermissionError as error:
                # A Windows file observer can briefly lock the freshly written catalog.
                if (attempt == 2 or getattr(error, 'winerror', None) not in (5, 32, 33)
                        or error.filename != str(catalog.with_suffix('.pending'))
                        or error.filename2 != str(catalog)):
                    raise
                logging.warning('Windows is still using the staging catalog. Retrying preparation.')
                time.sleep(0.25 * (attempt + 1))
    android_runtime.prepare_data = prepare_catalog
    try:
        desktop_runtime.main()
    finally:
        android_archive.stop()

if __name__ == '__main__':
    main()
