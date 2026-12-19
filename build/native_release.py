"""Assemble the playable native Windows directory from the user's inputs."""
import ctypes
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import zipfile

ROOT = Path(__file__).resolve().parents[1]
NATIVE = ROOT/'build/native_player'
MASTER = '20240404193219.bin.e'
MASTER_HASH = '60555788242de9a0580b0d86f6d109d67bd9cabd16d7bcda9b9a99745f270778'
UNITY_FILES = (
    ('WindowsPlayer.exe', 'WindowsPlayer.exe', '4d9db0c89373dea23d8c976ef7c302910979656aacd4df86e156e6d07ddaf48d'),
    ('UnityPlayer.dll', 'UnityPlayer.dll', '2c0409bc76f3c69f741a94e0bc8c167ecab231dfc1a62f7c20e5ca8160d781d5'),
    ('Data/Resources/unity default resources', 'WindowsPlayer_Data/Resources/unity default resources',
     '28f34dd870e9ef576828fca791d86a90f932a3d6814b947dc191fbed2354b888'),
)


def digest(path):
    with Path(path).open('rb') as stream:
        return hashlib.file_digest(stream,'sha256').hexdigest()


def run(*args, **kwargs):
    subprocess.run(list(map(str, args)), check=True, **kwargs)


def module(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    obj = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(obj)
    return obj


def archive_server_source(a, bunker, work, go):
    """Prepare the pinned Go module shared by Bunker's server and Archive."""
    server = bunker/'server'
    if (server/'gen/proto/gacha.pb.go').is_file() and (server/'mobile').is_dir():
        return server
    if a.no_download and not (server/'mobile').is_dir():
        raise ValueError('Supply a prepared Bunker server checkout with --bunker for an offline build')
    if a.bunker:
        # An explicitly supplied checkout belongs to the player. Generate in our cache.
        copy = work/('bunker-build-source-'+(bunker/'VERSION').read_text().strip())
        if not copy.exists():
            run('git', 'clone', '--config', 'core.autocrlf=false', '--no-hardlinks', bunker, copy)
        bunker = copy
        server = bunker/'server'
    if not (server/'mobile').is_dir():
        run('git','submodule','update','--init','--recursive', *(['--no-fetch'] if a.no_download else []), cwd=bunker)
        # Bunker runs git archive and git apply in its own subprocesses. Keep
        # their Go and embedded SQL output identical on every Windows checkout.
        git_env = os.environ.copy()
        index = int(git_env.get('GIT_CONFIG_COUNT', '0'))
        git_env.update(GIT_CONFIG_COUNT=str(index+1))
        git_env[f'GIT_CONFIG_KEY_{index}'] = 'core.autocrlf'
        git_env[f'GIT_CONFIG_VALUE_{index}'] = 'false'
        run(sys.executable, '-X', 'utf8', '-c',
            'import runpy,sys; from pathlib import Path; sys.path.insert(0,str(Path(sys.argv[1]).parent)); '
            'runpy.run_path(sys.argv[1],run_name="__main__")', bunker/'scripts/prepare.py', cwd=bunker, env=git_env)
    if not (server/'gen/proto/gacha.pb.go').is_file():
        protoc = shutil.which('protoc')
        if not protoc:
            raise ValueError('Install protoc on PATH, or supply a prepared Bunker server with --bunker')
        env = os.environ.copy()
        plugins = work/'proto-tools'
        plugins.mkdir(exist_ok=True)
        env['GOBIN'] = str(plugins)
        if a.no_download:
            env['GOPROXY'] = 'off'
            env['GOTOOLCHAIN'] = 'local'
        for name, pkg in [('protoc-gen-go','google.golang.org/protobuf/cmd/protoc-gen-go@v1.36.11'),
                          ('protoc-gen-go-grpc','google.golang.org/grpc/cmd/protoc-gen-go-grpc@v1.6.1')]:
            if not (plugins/(name+'.exe')).exists() and not shutil.which(name):
                run(go,'install',pkg,env=env)
        env['PATH'] = str(plugins)+os.pathsep+env['PATH']
        manifest = (server/'Makefile').read_text(encoding='utf-8').splitlines()
        protos, = [line.partition('=')[2].split() for line in manifest if line.startswith('PROTO_USED =')]
        run(protoc, '-I', '.', *protos, '--go_out=.', '--go_opt=module=lunar-tear/server',
            '--go-grpc_out=.', '--go-grpc_opt=module=lunar-tear/server', cwd=server, env=env)
    return server


def patch_runtime_library(image, bunker, work, cxx, region='global'):
    """Apply Bunker's regional fixes to the input of the recompiler."""
    mobile = bunker/'android/app/src/main/cpp'
    helper = work/'bunker-library-patches.dll'
    cc = cxx.with_name(cxx.name.replace('g++','gcc'))
    run(cc, '-std=c11','-O2','-shared','-static','-I'+str(mobile),
        *(['-DREINCOMP_JP'] if region == 'jp' else []),
        NATIVE/'bunker-library-patches.c', *(mobile/(name+'.c') for name in
        ('text_buffer','remain_days','gimmick_capacity','camera_edge')), '-o', helper)
    # In both SHA-verified ELF files the executable segment is addressed at
    # its file offset. The upstream modules verify every original instruction.
    library = ctypes.CDLL(str(helper))
    try:
        apply = library.apply_bunker_library_patches
        apply.argtypes = [ctypes.POINTER(ctypes.c_ubyte)]
        apply.restype = ctypes.c_char_p
        patched = bytearray(image)
        failure = apply((ctypes.c_ubyte * len(patched)).from_buffer(patched))
        if failure:
            raise ValueError(f'Bunker code patch did not match: {failure.decode()}')
        return patched
    finally:
        # The caller can retry or remove its build directory in this process.
        from _ctypes import FreeLibrary
        FreeLibrary(library._handle)


def prepare_story_challenges(app):
    # Bunker has the fixed-party rule. The launcher runs this before the server starts (story_enemies.go).
    shutil.copy2(NATIVE/'migrate_story_enemies.py', app)
    prepare_mod_library(app)


def prepare_mod_library(app, mobile=None):
    # Keep the extra layer in the shared transformation, including calendar
    # rebuilds, restored snapshots and pre-launch migrations.
    shutil.copytree(NATIVE/'external_mods', app/'external_mods', dirs_exist_ok=True,
                    ignore=shutil.ignore_patterns('__pycache__', '*.py[co]'))
    path = app/'android_challenges.py'
    source = path.read_text(encoding='utf-8')
    if 'from external_mods import tables' not in source:
        for old, new in (
            ('import msgpack\n', 'import msgpack\nfrom external_mods import tables as external_tables\n'),
            ('if not changes_data(settings) and not words:', 'if not changes_data(settings) and not words and not external_tables.selected():'),
            ('if changes_data(settings) or words:', 'if changes_data(settings) or words or external_tables.selected():'),
            ('    android_master_text.apply(toc, blob, changed, words)',
             '    android_master_text.apply(toc, blob, changed, words)\n    external_tables.apply(toc, blob, changed)'),
            ('imported = (changes_data(settings) or want["texts"])',
             'imported = (changes_data(settings) or want["texts"] or external_tables.selected())'),
        ):
            if source.count(old) != 1:
                raise ValueError(f'Bunker challenge integration changed at {old!r}')
            source = source.replace(old, new)
        path.write_text(source, encoding='utf-8')
    if 'external_effects.effective(' not in source:
        marker = '    return android_mods.read_settings()'
        if source.count(marker) != 1:
            raise ValueError('Bunker challenge settings changed')
        source = source.replace(marker, '    from external_mods import effects as external_effects\n'
                                '    return external_effects.effective(android_mods.read_settings())')
        path.write_text(source, encoding='utf-8')
    pages = [app/'android_mods.py', app/'web/templates/mods.html', app/'web/static/js/mods.js']
    if 'external_effects.effective(' not in pages[0].read_text(encoding='utf-8'):
        with tempfile.TemporaryDirectory() as scratch:
            for original, patched in patched_sources(pages, NATIVE/'external-settings.patch', Path(scratch)).items():
                shutil.copyfile(patched, original)
    if 'hardEnemiesSubjugation' not in source:
        with tempfile.TemporaryDirectory() as scratch:
            for original, patched in patched_sources([path, pages[0]], NATIVE/'hard-enemies.patch', Path(scratch)).items():
                shutil.copyfile(patched, original)
    prepare_challenge_text(app, mobile)


def prepare_challenge_text(app, mobile):
    # Use a new help key so older packs cannot promise that bosses are always exempt.
    english = {
        "pods.mods.mod.hard_enemies_scope": "Multiplies enemy HP, attack and defense. Main-story battles with a fixed party stay unchanged.",
        "pods.mods.mod.include_subjugation": "Include Subjugation bosses",
        "pods.mods.mod.include_subjugation_info": "Applies the Hard enemies multiplier to Subjugation bosses. Rewards still depend on your score. Has no effect when Hard enemies is off.",
    }
    paths = [app/'bunker_en.json']
    if mobile:
        # When running the tests in a checkout, bunker_text prefers this catalogue.
        paths.append(mobile/'translations/bunker/en.json')
    for path in paths:
        if path.is_file():
            data = json.loads(path.read_bytes())
            if any(data.get(k) != v for k, v in english.items()):
                data.update(english)
                path.write_text(json.dumps(data, ensure_ascii=False, indent=2) + '\n', encoding='utf-8', newline='\n')
    path = app/'shipped_languages/it.json'
    if path.is_file():
        pack = json.loads(path.read_bytes())
        italian = {
            "pods.mods.mod.hard_enemies_scope": "Moltiplica HP, attacco e difesa dei nemici. Gli scontri della storia principale con gruppo fisso restano invariati.",
            "pods.mods.mod.include_subjugation": "Includi i boss di soggiogamento",
            "pods.mods.mod.include_subjugation_info": "Applica il moltiplicatore di Nemici più forti ai boss di soggiogamento. Le ricompense dipendono ancora dal punteggio. Non ha effetto se Nemici più forti è disattivato.",
        }
        if any(pack['bunker'].get(k) != v for k, v in italian.items()):
            pack['bunker'].update(italian)
            path.write_text(json.dumps(pack, ensure_ascii=False, separators=(',', ':')) + '\n', encoding='utf-8', newline='\n')


def prepare_challenge_tests(tools):
    """Update Bunker's tests in a disposable desktop test tree or the integrated mobile tree."""
    for name in ('test_challenges.py', 'test_challenges_live.py', 'test_master_text_live.py', 'test_mods.py'):
        path = tools/name
        if path.is_file() and 'hardEnemiesSubjugation' not in path.read_text(encoding='utf-8'):
            with tempfile.TemporaryDirectory() as scratch:
                patch = NATIVE/'tests'/path.with_suffix('.patch').name
                shutil.copyfile(patched_sources([path], patch, Path(scratch))[path], path)


def prepare_input_bindings(app, mobile=None):
    """Backport the editor to the pinned Python tree and mobile adapters when needed."""
    def apply(path, patch):
        run('git', '-c', 'core.autocrlf=false', 'apply', '--no-index', '--ignore-space-change',
            NATIVE/patch, cwd=path,
            env={**os.environ, 'GIT_CEILING_DIRECTORIES': str(path.resolve().parent)})
    if not (app/'input_bindings.py').exists():
        apply(app, 'control-bindings.patch')
    if mobile is not None:
        cpp = mobile/'android/app/src/main/cpp'
        if not (cpp/'mobile_bindings.h').exists():
            apply(mobile, 'mobile-bindings.patch')
        if not (cpp/'control_bindings.h').exists():
            shutil.copyfile(NATIVE/'control_bindings.h', cpp/'control_bindings.h')


def prepare_calendar_bonuses(app):
    """Backport the historical quest drops and box routes to Bunker 2.2.0."""
    calendar = app/'android_calendar.py'
    if 'def add_run_bonuses(' not in calendar.read_text(encoding='utf-8'):
        with tempfile.TemporaryDirectory() as scratch:
            patched = patched_sources([calendar], NATIVE/'calendar-bonuses.patch', Path(scratch))
            shutil.copyfile(patched[calendar], calendar)
    if 'variation_levels.json' not in calendar.read_text(encoding='utf-8'):
        with tempfile.TemporaryDirectory() as scratch:
            patched = patched_sources([calendar], NATIVE/'variation-levels.patch', Path(scratch))
            shutil.copyfile(patched[calendar], calendar)
    for name in ('variation_runs.json', 'variation_levels.json'):
        if not (app/name).exists():
            shutil.copyfile(NATIVE/'summons'/name, app/name)


def prepare_content(app):
    """Stage the picker, calendar and standalone builder from the same preset."""
    from game_regions import PROFILES
    patcher = app/'patcher/patch_masterdata.py'
    files = [app/'android_patcher.py', app/'android_content.py', patcher, app/'android_calendar.py']
    if 'def _content_defaults(' not in files[0].read_text(encoding='utf-8'):
        with tempfile.TemporaryDirectory() as scratch:
            for original, patched in patched_sources(files, NATIVE/'content.patch', Path(scratch)).items():
                shutil.copyfile(patched, original)
    prepare_calendar_bonuses(app)
    if 'def register_builder(' not in files[0].read_text(encoding='utf-8'):
        with tempfile.TemporaryDirectory() as scratch:
            startup = [files[0], app/'android_runtime.py']
            for original, patched in patched_sources(startup, NATIVE/'builder-install.patch', Path(scratch)).items():
                shutil.copyfile(patched, original)
    recipes = json.loads((NATIVE/'everything.json').read_bytes())
    defaults = {profile['masterSHA256']: recipes[key] for key, profile in PROFILES.items()}
    lines = patcher.read_text(encoding='utf-8').splitlines(keepends=True)
    index, = (i for i, line in enumerate(lines) if line.startswith('BUILDER_DEFAULTS = '))
    lines[index] = f'BUILDER_DEFAULTS = {defaults!r}\n'
    patcher.write_text(''.join(lines), encoding='utf-8', newline='\n')
    # Recognise both native and browser-compressed copies without modifying a save.
    selections = builder_selections()
    reader = (ROOT/'recompiler/web/master_digest.py').read_text(encoding='utf-8')
    (patcher.parent/'master_digest.py').write_text(
        reader + f'\nBUILDER_SELECTIONS = {selections!r}\n', encoding='utf-8', newline='\n')


def prepare_desktop_app(app):
    # Backport Bunker's UI changes to the staged copy until the release pin
    # includes them. Keep the player's checkout and its revision untouched.
    if 'pod_static.mount(' not in (app/'android_runtime.py').read_text(encoding='utf-8'):
        run('git', '-c', 'core.autocrlf=false', 'apply', '--no-index', '--ignore-space-change',
            NATIVE/'bunker-ui.patch', cwd=app,
            env={**os.environ, 'GIT_CEILING_DIRECTORIES': str(app.resolve().parent)})
        shutil.copyfile(NATIVE/'pod_static.py', app/'pod_static.py')
    prepare_input_bindings(app)
    prepare_desktop_cursor(app)
    prepare_native_movement_option(app)
    if 'def game_texts(' not in (app/'bunker_text.py').read_text(encoding='utf-8'):
        run('git', '-c', 'core.autocrlf=false', 'apply', '--no-index', '--ignore-space-change',
            NATIVE/'archive-language.patch', cwd=app,
            env={**os.environ, 'GIT_CEILING_DIRECTORIES': str(app.resolve().parent)})
    prepare_story_challenges(app)
    prepare_content(app)
    summons = NATIVE/'summons'
    picker = [app/'android_content.py', app/'bunker_content.py',
              app/'web/static/js/content.js', app/'web/static/css/content.css', app/'web/templates/patcher.html']
    if 'def japanese_campaigns(' not in picker[0].read_text(encoding='utf-8'):
        with tempfile.TemporaryDirectory() as scratch:
            for original, patched in patched_sources(picker, summons/'picker.patch', Path(scratch)).items():
                shutil.copyfile(patched, original)
    shutil.copyfile(summons/'japanese.json', app/'desktop_japanese.json')


def prepare_native_movement_option(app, mobile=None):
    """Native gamepad movement (docs/gamepad-movement.md) as a Controller page setting on every player, so
    that saving the page keeps it. The game reads native_movement= from controller.conf."""
    controller, platforms = app/'android_controller.py', app/'android_platforms.py'
    source = controller.read_text(encoding='utf-8')
    if '"native_movement"' not in source:
        steps = (('\nLABELS = {\n', '\nOPTIONS["native_movement"] = SWITCH\nDEFAULTS["native_movement"] = "off"\nLABELS = {\n'),
                 ('    "ring_fade": ("pods.controller.setting.ring_fade", "pods.controller.setting.ring_fade_info"),\n',
                  '    "ring_fade": ("pods.controller.setting.ring_fade", "pods.controller.setting.ring_fade_info"),\n'
                  '    "native_movement": ("pods.controller.setting.native_movement", "pods.controller.setting.native_movement_info"),\n'))
        for old, new in steps:
            if source.count(old) != 1:
                raise ValueError(f'Bunker controller settings changed at {old!r}')
            source = source.replace(old, new)
        controller.write_text(source, encoding='utf-8', newline='\n')
    for path in (controller, platforms):
        source = path.read_text(encoding='utf-8')
        if 'native_movement=native_movement' in source:
            continue
        for old, new in (('ring_fade: str = Form("on"),', 'ring_fade: str = Form("on"), native_movement: str = Form("off"),'),
                         ('ring_fade=ring_fade', 'ring_fade=ring_fade, native_movement=native_movement')):
            if source.count(old) != 1:
                raise ValueError(f'Bunker controller page changed in {path.name} at {old!r}')
            source = source.replace(old, new)
        path.write_text(source, encoding='utf-8', newline='\n')
    english = {
        "pods.controller.setting.native_movement": "Native gamepad movement",
        "pods.controller.setting.native_movement_info": "The left stick walks through the game's own movement instead of a simulated finger, "
            "and the D-pad walks on the field. Off by default. On a phone it applies to the field: real-time battles still steer with the finger.",
    }
    paths = [app/'bunker_en.json']
    if mobile:
        paths.append(mobile/'translations/bunker/en.json')
    for path in paths:
        if path.is_file():
            data = json.loads(path.read_bytes())
            if any(data.get(k) != v for k, v in english.items()):
                data.update(english)
                path.write_text(json.dumps(data, ensure_ascii=False, indent=2) + '\n', encoding='utf-8', newline='\n')


def prepare_desktop_cursor(app):
    """Add the PC-only settings after the shared controller editor is present."""
    for marker, patch in (('pods.controller.setting.gamepad', 'gamepad.patch'),
                          ('import desktop_cursor', 'desktop-cursor.patch'),
                          ('background_gamepad', 'background-gamepad.patch')):
        if marker in (app/'android_controller.py').read_text(encoding='utf-8'):
            continue
        run('git', '-c', 'core.autocrlf=false', 'apply', '--no-index', '--ignore-space-change',
            NATIVE/patch, cwd=app,
            env={**os.environ, 'GIT_CEILING_DIRECTORIES': str(app.resolve().parent)})
    shutil.copy2(NATIVE/'desktop_cursor.py', app)
    shutil.copy2(NATIVE/'desktop-cursor.html', app/'web/templates')
    for ext in ('js', 'css'):
        shutil.copy2(NATIVE/f'desktop-cursor.{ext}', app/'web/static'/ext)


def prepare_windows_pod_files(pods, bunker, offline=False):
    from webview2 import bootstrapper
    bootstrapper(pods, offline=offline)
    # Keep the packaged Python runtime and wheels, and take the app itself
    # from the same prepared Bunker checkout as the Windows server.
    app = pods/'app'
    shutil.copytree(bunker/'android/app/src/main/python', app, dirs_exist_ok=True,
                    ignore=shutil.ignore_patterns('__pycache__', '*.py[co]'))
    prepare_desktop_app(app)
    version = pods/'VERSION'
    with version.open('rb') as stream:
        previous = stream.readline()
        packages = stream.read()
    if not previous.startswith(b'Bunker '):
        raise ValueError('Unexpected Pod Programs version file')
    version.write_bytes(b'Bunker '+(bunker/'VERSION').read_bytes().strip()+b'\n'+packages)
    # Windows _commit needs a writable descriptor, including when the bytes
    # were just written by copyfile. Keep Bunker's fsync before each replace.
    for name, files in [('android_patcher.py', ('backup', 'candidate')), ('android_runtime.py', ('stage',))]:
        path = app/name
        source = path.read_text(encoding='utf-8')
        updated = source
        for file in files:
            original = f'with {file}.open("rb") as handle:'
            writable = f'with {file}.open("r+b") as handle:'
            if updated.count(original) + updated.count(writable) != 1:
                raise ValueError(f'The pinned Bunker {name} file flush changed')
            updated = updated.replace(original, writable)
        if source != updated:
            path.write_text(updated, encoding='utf-8')
    add_desktop_pages(app)


def add_desktop_pages(app):
    """Adapt the packaged Pod Programs pages for both desktop players."""
    run(sys.executable, NATIVE/'startup_backport.py', app)
    templates = app/'web/templates'
    shutil.copy2(NATIVE/'desktop-display.html', templates)
    add_mod_pages(app)
    adapt_desktop_archive(app)


def add_mod_pages(app):
    # The directory has a single Mods entry. Both sources share its header.
    path = app/'web/templates/base.html'
    source = path.read_text(encoding='utf-8')
    marker = '  <main>'
    enabled = '{% if active in ("mods", "external-mods") and request.app.state.external_mods %}'
    sheet = '  <link rel="stylesheet" href="{{ static_prefix }}/static/external-mods.css">'
    sources = '\n    ' + enabled + """
    <nav class="mod-sources" aria-label="Mod source">
      {% for key, name in [("mods", "Built-in mods"), ("external-mods", "External mods")] %}
      {% if active == key %}<span aria-current="page">{{ name }}</span>
      {% else %}<a href="/{{ key }}">{{ name }}</a>{% endif %}
      {% endfor %}
    </nav>
    {% endif %}"""
    if sources not in source and '<nav class="mod-sources"' not in source:
        if source.count(marker) != 1 or source.count('</head>') != 1:
            raise ValueError('Pod Programs main section changed')
        source = source.replace('</head>', f'  {enabled}\n{sheet}\n  {{% endif %}}\n</head>')
        path.write_text(source.replace(marker, marker + sources), encoding='utf-8')
    for name in ('external-mods.css', 'external-mods.js'):
        shutil.copy2(NATIVE/name, app/'web/static'/name)


def adapt_desktop_archive(app):
    templates = app/'web/templates'
    # The launcher's home page and the in-game Bunker already open the Archive.
    # Releases before 0.6.1 also put an untranslated Archive link in the Pod
    # Programs menu; a kit built from one of them still carries it.
    base = templates/'base.html'
    source = base.read_text(encoding='utf-8')
    link = '<a href="/bunker/archive">Archive</a>\n    '
    if link in source:
        base.write_text(source.replace(link, '', 1), encoding='utf-8')
    # Pod Programs links into the Archive with "bunker-archive:" + a path (the
    # timeline, and the Content section's costumes and weapons since Bunker 1.15):
    # on the desktop the Archive is served at /bunker/archive.
    patcher = templates/'patcher.html'
    page = patcher.read_text(encoding='utf-8').replace('"bunker-archive:" + ', '"/bunker/archive" + ')
    if 'bunker-archive:' in page:
        raise ValueError('Pod Programs links to the Archive in a way the desktop pages do not rewrite')
    patcher.write_text(page, encoding='utf-8')


def quest_overlay(source, work):
    """Share the quest fixes and their tests across both desktop servers."""
    internal = (source/'internal').resolve()
    quests = internal/'questflow'
    replacements = {}
    missions = quests/'quest_mission.go'
    if 'h.Config.QuestMissionBigWinBonusPower' not in missions.read_text(encoding='utf-8'):
        files = [internal/'masterdata/config.go', internal/'masterdata/quest.go',
                 missions, quests/'quest_mission_test.go']
        replacements = patched_sources(files, NATIVE/'force-bonus.patch', work/'force-bonus-overlay')
        replacements[quests/'force_bonus_test.go'] = NATIVE/'tests/force_bonus_test.go'

    # Bunker 1.17.3 leaves the Cage active when the first scene after a
    # door reports UpdateMainQuestSceneProgress. A newer prepared checkout
    # can already include Bunker's lunar-tear-cage-exit.patch.
    scene = quests/'scene.go'
    if 'if user.PortalCageStatus.IsCurrentProgress && !user.MainQuest.SavedContext.Active' not in scene.read_text(encoding='utf-8'):
        replacements[scene] = patched_go_file(scene, NATIVE/'cage-exit.patch', work/'cage-overlay')
    return replacements


def external_gameplay_overlay(source, work):
    """The server and both phone libraries read exactly the same local rule document."""
    internal = (source/'internal').resolve()
    files = [internal/'mods/mods.go', internal/'runtime/granter.go']
    overlay = {}
    if 'withExternal(' not in files[0].read_text(encoding='utf-8'):
        overlay = patched_sources(files, NATIVE/'external-gameplay.patch', work/'external-gameplay')
    mods = overlay.get(files[0], files[0])
    if 'HardEnemiesSubjugation' not in mods.read_text(encoding='utf-8'):
        overlay[files[0]] = patched_go_file(mods, NATIVE/'hard-enemies-server.patch', work/'hard-enemies')
    overlay[internal/'mods/external.go'] = NATIVE/'external-gameplay.go'
    services = [internal/'service'/file for file in ('data.go', 'quest_main.go', 'quest_event.go', 'quest_extra.go')]
    if 'mods.ExternalStory(' not in services[0].read_text(encoding='utf-8'):
        overlay.update(patched_sources(services, NATIVE/'external-progress.patch', work/'external-progress'))
    overlay[internal/'mods/external_progress.go'] = NATIVE/'external-progress.go'
    # Keep local policies when importing a save. All backup writers use
    # the same optional checkpoint document produced by PrepareBackup.
    mobile = internal.parent/'mobile'
    overlay[mobile/'external_saves.go'] = NATIVE/'external-saves.go'
    for file, marker, patch in [(mobile/'saves.go', 'restoreStories(stage)', 'external-saves'),
                                (mobile/'server.go', 'prepareStories(root)', 'external-backup'),
                                (internal.parent/'cmd/bunker-server/saves.go', 'external-checkpoints.json',
                                 'external-export')]:
        if marker not in file.read_text(encoding='utf-8'):
            overlay[file] = patched_go_file(file, NATIVE/(patch+'.patch'), work/patch)
    return overlay


def calendar_overlay(source, work, replacements):
    """Backport the calendar's event boxes and reconstructed notice corrections."""
    internal = (source/'internal').resolve()

    def apply_stage(name, *targets):
        # Prepared phone trees may already contain some of the calendar fixes.
        inputs = [replacements.get(target, target) for target in targets]
        changes = patched_sources(inputs, NATIVE/(name + '.patch'), work/name)
        for target, original in zip(targets, inputs):
            replacements[target] = changes[original]

    boxes = internal/'masterdata/bunker_variation_boxes.go'
    stock = internal/'masterdata/bunker_variation_stock.go'
    events = internal/'masterdata/bunker_variation_events.go'
    draw = internal/'gacha/bunker_eventbox.go'
    catalog = internal/'masterdata/bunker_event_summons.go'
    details = internal/'service/bunker_prize_details.go'
    if not boxes.is_file():
        apply_stage('variation-boxes', draw, catalog, details)
    if not stock.is_file():
        apply_stage('variation-stock', draw, catalog)
    if not events.is_file():
        apply_stage('variation-events', draw, catalog, details)
        # The service and masterdata files have the same basename.
        apply_stage('variation-progress', internal/'service/bunker_event_summons.go')
        for file in (boxes, stock, events, internal/'gacha/bunker_variation_test.go'):
            replacements[file] = NATIVE/'summons'/file.name

    # On mobile the handler comes from upstream during prepare.py. The
    # desktop already has the generated file, possibly patched above.
    handler = internal/'gacha/handler.go'
    original = replacements.get(handler, handler)
    if original.is_file() and 'h.Granter.GrantFullAs(user, model.PossessionTypeCompanion' not in original.read_text(encoding='utf-8'):
        replacements[handler] = patched_sources([original], NATIVE/'variation-companions.patch',
                                                work/'variation-companions', strip=4)[original]

    target = (source/'internal/service/bunker_notices.go').resolve()
    original = replacements.get(target, target)
    if 'func correctEventRewards(' not in original.read_text(encoding='utf-8'):
        replacements[target] = patched_go_file(original, NATIVE/'event-notices.patch', work/'event-notices')


# Bunker's fixes for re[in]comp 1.2 reports (pieces, repeat costumes, Zenith
# drops, hard explores, Lost Items piles): new files by package, and the
# changes to existing files as Bunker's overlays/ and patches/ hold them.
REPORTED = NATIVE/'reported'
REPORTED_FILES = {
    'store': ('bunker_pieces.go', 'bunker_pieces_test.go'),
    'masterdata': ('bunker_dup_awaken.go', 'bunker_dup_awaken_test.go'),
    'gacha': ('bunker_dup_grade.go', 'bunker_dup_grade_test.go'),
    'questflow': ('bunker_rare_drops.go', 'bunker_rare_drops_test.go'),
    'service': ('bunker_lost_items.go', 'bunker_reported_fixes_test.go'),
}


def changed_files(patch, prefix):
    """The files a git patch changes, relative to prefix."""
    names = re.findall(r'^\+\+\+ b/(\S+)$', patch.read_text(encoding='utf-8'), re.M)
    return [name.removeprefix(prefix) for name in names if name.startswith(prefix)]


def reported_fixes_overlay(source, work, replacements):
    """Backport Bunker's fixes for the 1.2 reports onto a prepared server."""
    internal = (source/'internal').resolve()
    if (internal/'store/bunker_pieces.go').is_file():
        return
    for package, names in REPORTED_FILES.items():
        for name in names:
            replacements[internal/package/name] = REPORTED/name
    scratch = (work/'reported-fixes').resolve()
    scratch.mkdir(parents=True, exist_ok=True)
    for patch, prefix in ((REPORTED/'overlays.patch', 'overlays/server/'), (REPORTED/'hooks.patch', 'server/')):
        for name in changed_files(patch, prefix):
            target = (source/name).resolve()
            staged = scratch/name
            staged.parent.mkdir(parents=True, exist_ok=True)
            staged.write_text(replacements.get(target, target).read_text(encoding='utf-8'), encoding='utf-8', newline='\n')
            replacements[target] = staged
        run('git', '-c', 'core.autocrlf=false', 'apply', '--no-index', '-p'+str(1+prefix.count('/')), patch,
            cwd=scratch, env={**os.environ, 'GIT_CEILING_DIRECTORIES': str(scratch.parent)})


def stage_reported_fixes(bunker):
    """Put the same fixes in a Bunker build tree's overlays and patches.
    Returns whether prepare.py must regenerate the server."""
    overlays = bunker/'overlays/server/internal'
    if (overlays/'store/bunker_pieces.go').is_file():
        return False
    run('git', '-c', 'core.autocrlf=false', 'apply', '--no-index', REPORTED/'overlays.patch', cwd=bunker,
        env={**os.environ, 'GIT_CEILING_DIRECTORIES': str(bunker.parent)})
    for package, names in REPORTED_FILES.items():
        for name in names:
            (overlays/package).mkdir(parents=True, exist_ok=True)
            shutil.copyfile(REPORTED/name, overlays/package/name)
    shutil.copyfile(REPORTED/'hooks.patch', bunker/'patches/zzzzz-reported-fixes.patch')
    return True


def server_overlay(source, work):
    """Shared desktop changes to the pinned Bunker server."""
    replacements = quest_overlay(source, work)
    replacements.update(external_gameplay_overlay(source, work))
    for package, name in [('questflow', 'external_quest_test.go'), ('runtime', 'external_grant_test.go'),
                          ('mods', 'external_progress_test.go'), ('mods', 'external_server_test.go')]:
        replacements[(source/'internal'/package/name).resolve()] = NATIVE/'tests'/name
    replacements[(source/'mobile/external_saves_test.go').resolve()] = NATIVE/'tests/external_saves_test.go'
    # Backport regional language bundles and report when the client needs a fresh list.
    translation = (source/'internal/translation').resolve()
    if 'UseJapaneseText(' not in (translation/'translator.go').read_text(encoding='utf-8'):
        files = [translation/name for name in ('build.go', 'listcache.go', 'pack.go', 'status.go',
                                                'translator.go', 'translator_test.go')]
        files.append((source/'mobile/platforms.go').resolve())
        replacements.update(patched_sources(files, NATIVE/'regional-text.patch', work/'translation-overlay'))
    # The Japanese Map announcement references an image absent from the 3.7.1 library.
    banners = (source/'internal/translation/banners.go').resolve()
    if 'mapNewsPath' not in banners.read_text(encoding='utf-8'):
        replacements[banners] = patched_go_file(banners, NATIVE/'desktop-map-news.patch', work/'news-overlay')
        replacements[banners.with_name('desktop_map_news.go')] = NATIVE/'server/desktop_map_news.go'
        replacements[banners.with_name('desktop_map_news_test.go')] = NATIVE/'tests/desktop_map_news_test.go'
    # Newer shared servers already include the regional catalogue and draw rules.
    master = (source/'internal/masterdata').resolve()
    if (master/'bunker_japanese.go').is_file():
        calendar_overlay(source, work, replacements)
        reported_fixes_overlay(source, work, replacements)
        return replacements
    summons = NATIVE/'summons'
    originals = [master/name for name in ('gacha.go', 'bunker_content_summons.go',
                                           'bunker_summon_rules.go', 'gacha_pool.go', 'shop.go')]
    originals += [master.parent/name for name in ('store/types.go', 'gacha/draw.go',
                                                  'gacha/bunker_guarantee.go', 'gacha/handler.go',
                                                  'gacha/bunker_mods.go')]
    replacements.update(patched_sources(originals, summons/'catalog.patch', work/'catalog-overlay'))
    replacements[master.parent/'gacha/desktop_slots_test.go'] = summons/'slots_test.go'
    service = master.parent/'service'
    draws = [service/name for name in ('gacha.go', 'bunker_gacha_details.go',
                                        'bunker_gacha_page.go', 'bunker_notices.go', 'shop.go')]
    replacements.update(patched_sources(draws, summons/'draw.patch', work/'draw-overlay'))
    calendar_overlay(source, work, replacements)
    reported_fixes_overlay(source, work, replacements)
    replacements[service/'desktop_regional_details.go'] = summons/'details.go'
    replacements[service/'desktop_summons_test.go'] = summons/'service_test.go'
    for name in ('reruns.go', 'reruns_test.go', 'japanese.go', 'japanese.json', 'japanese_test.go'):
        replacements[master/('desktop_'+name)] = summons/name
    return replacements


def windows_server_overlay(source, work):
    # Bunker 2.0.5 handles Windows master snapshots, replaceable asset
    # handles, and notice pack paths in the shared server.
    web = (source/'internal/service/bunker_panel_web.go').resolve()
    shared = server_overlay(source, work)
    # Starts from the shared overlay's page, which keeps its header on top.
    pages = shared.get(web, web).read_text(encoding='utf-8')
    category = 'panel_mission|thumbnail|banner|character|weapon'
    if pages.count(category) != 1:
        raise ValueError('The pinned Bunker notice image routes changed')
    portraits = (work/'windows-notice-images.go').resolve()
    portraits.write_text(pages.replace(category, category+'|companion'), encoding='utf-8')
    details = web.with_name('bunker_gacha_details.go')
    # Bunker 2.1 ships the regional summon details directly. Older releases
    # supply the same file through the desktop backport in server_overlay.
    summon_details = patched_go_file(shared.get(details, details), NATIVE/'desktop-consumables.patch',
                                     work/'summons-overlay')
    octo = (source/'internal/service/octo.go').resolve()
    static_pages = patched_go_file(octo, NATIVE/'desktop-static-pages.patch', work/'web-overlay')
    list_bin = web.with_name('listbin.go')
    resource_index = patched_go_file(list_bin, NATIVE/'desktop-resource-index.patch', work/'web-overlay')
    mobile = (source/'mobile/server.go').resolve()
    notice_delivery = patched_go_file(shared.get(mobile, mobile), NATIVE/'notice-delivery.patch', work/'web-overlay')
    return windows_archive_overlay(source, work, {
        **shared,
        web: portraits,
        details: summon_details, web.with_name('desktop_consumables.go'): NATIVE/'server/desktop_consumables.go',
        web.with_name('desktop_consumables_test.go'): NATIVE/'tests/desktop_consumables_test.go',
        octo: static_pages, octo.with_name('desktop_pages.go'): NATIVE/'server/desktop_pages.go',
        octo.with_name('desktop_pages_test.go'): NATIVE/'tests/desktop_pages_test.go',
        list_bin: resource_index,
        web.with_name('asset_index_test.go'): NATIVE/'tests/asset_index_test.go',
        mobile: notice_delivery,
    })


def build_windows_server(go, source, work, destination, env):
    overlay = windows_server_overlay(source, work)
    release = json.loads((ROOT/'bunker.lock.json').read_text())['bunker']['release'].removeprefix('v')
    flags = '-s -w -X lunar-tear/server/internal/bunkerversion.Version='+release
    run(go, 'build', '-trimpath', '-buildvcs=false', '-overlay='+str(overlay), '-ldflags='+flags,
        '-o', destination.resolve(), './cmd/bunker-server', cwd=source, env={**env, 'CGO_ENABLED': '0'})


def patched_go_file(original, patch, scratch):
    return patched_sources([original], patch, scratch)[original]


def patched_sources(originals, patch, scratch, strip=1):
    scratch = scratch.resolve()
    scratch.mkdir(parents=True, exist_ok=True)
    patched = {original: scratch/original.name for original in originals}
    for original, target in patched.items():
        target.write_text(original.read_text(encoding='utf-8'), encoding='utf-8', newline='\n')
    run('git', '-c', 'core.autocrlf=false', 'apply', '--no-index', f'-p{strip}', patch, cwd=scratch,
        env={**os.environ, 'GIT_CEILING_DIRECTORIES': str(scratch.parent)})
    return patched


def checked_archive_import(archive, work):
    # Keep verification inside the texture pack import guard.
    return patched_go_file(archive, NATIVE/'windows-resource-import.patch', work/'import-overlay')


def builder_selections():
    from game_regions import PROFILES
    cards = json.loads((NATIVE/'overview.json').read_bytes())
    return {p['masterTablesSHA256']: cards[region]['selection'] for region, p in PROFILES.items()}


def overview_profiles():
    """Embed the manual preset's counts and home IDs for each verified master."""
    from game_regions import PROFILES
    defaults = json.loads((NATIVE/'overview.json').read_bytes())
    lines = ['package overview', '', 'var builderProfiles = map[string]builderProfile{']
    for region, profile in PROFILES.items():
        card = defaults[region]
        homes = ', '.join(f'{i}: true' for i in card['homes'])
        lines.extend([
            f'\t"{profile["masterTablesSHA256"]}": {{',
            f'\t\thomes: map[int]bool{{{homes}}},',
            f'\t\tsummons: {card["summons"]}, events: {card["events"]}, fallback: {json.dumps(card["fallback"])},',
            '\t},',
        ])
    lines += ['}', '', 'var builderSelections = map[string]string{']
    for digest, selection in builder_selections().items():
        raw = json.dumps(selection, separators=(',', ':'))
        lines.append(f'\t"{digest}": {json.dumps(raw)},')
    return '\n'.join([*lines, '}', ''])


def overview_overlay(source, work):
    home = (source/'mobile/overview').resolve()
    if not (home/'home.js').is_file():
        return {}
    scratch = (work/'overview-overlay').resolve()
    scratch.mkdir(parents=True, exist_ok=True)
    # Go embeds the page and computes its CSP hashes from these same bytes.
    overlay = {}
    if 'restTimer' not in (home/'home.js').read_text(encoding='utf-8'):
        overlay.update(patched_sources([home/'home.html', home/'home.js', home/'home.css'],
                                       NATIVE/'bunker-overview.patch', scratch))
    catalog = home/'catalog.go'
    code = catalog.read_text(encoding='utf-8')
    if 'missingCatalogue(data, tools)' not in code:
        original = catalog
        # Upgrade previously staged mobile trees before applying the new patch.
        if 'builderTableDigests' in code or 'builderProfiles' in code:
            if 'builderProfiles' in code:
                code = code[:code.index('type builderProfile struct')] + code[code.index('func (c *catalog) schedule('):]
                code = code.replace('\tvar selected map[int]bool\n\tcal, err', '\tcal, err').replace(
                    '\tif out.Mode != "calendar" && selected == nil {', '\tvar selected map[int]bool\n\tif out.Mode != "calendar" {')
            start = code.index('\t} else if os.IsNotExist(err)', code.index('func (c *catalog) schedule('))
            end = code.index('\n\t}\n\tif out.Mode == "setup"', start)
            original = scratch/'catalog.go'
            original.write_text(code[:start] + code[end+1:], encoding='utf-8', newline='\n')
        overlay[catalog] = patched_go_file(original, NATIVE/'overview-content.patch', scratch)
    content = home/'content.go'
    if 'supplementSelection(' not in content.read_text(encoding='utf-8'):
        overlay[content] = patched_go_file(content, NATIVE/'overview-summons.patch', scratch)
    overlay[home/'builder_install.go'] = NATIVE/'server/builder_install.go'
    # A prepared mobile tree may be staged again after a preset update.
    profiles = scratch/'builder_profiles.go'
    profiles.write_text(overview_profiles(), encoding='utf-8', newline='\n')
    overlay[home/profiles.name] = profiles
    overlay[(source/'internal/masterdata/memorydb/table_digest.go').resolve()] = NATIVE/'server/table_digest.go'
    return overlay


def windows_archive_overlay(source, work, extra=None):
    # Apply the same streaming verifier to the server's local imports and
    # the Archive helper's resumable HTTP imports.
    archive = (source/'mobile/archive.go').resolve()
    checked = checked_archive_import(archive, work)
    replacements = {archive: checked, archive.with_name('resource_workers_windows.go'): NATIVE/'resource_workers.go',
                    **overview_overlay(source, work), **(extra or {})}
    overlay = (work/('windows-server-overlay.json' if extra else 'windows-archive-overlay.json')).resolve()
    overlay.write_text(json.dumps({'Replace': {str(k): str(v) for k,v in replacements.items()}}), encoding='utf-8')
    return overlay


def archive_sources(server):
    # Earlier Bunker releases still serve the original setup page.
    files = [NATIVE/'archive_media.go', NATIVE/'resource_archive.go']
    if (server/'mobile/overview.go').is_file():
        files.append(NATIVE/'archive_overview.go')
    return files


def build_archive_helper(go, source, work, game, env):
    overlay = windows_archive_overlay(source, work)
    run(go, 'build', '-trimpath', '-overlay='+str(overlay), '-o', game/'archive-media.exe',
        *archive_sources(source), cwd=source, env=env)


def build_player_entry(cxx, original, destination, work):
    # Keep the verified Unity manifest, version information and icon groups.
    # The existing branding step still applies the APK's icons afterwards.
    resources = work/'player-resources.o'
    windres = cxx.with_name(cxx.name.replace('g++', 'windres'))
    run(windres, '-J', 'coff', '-O', 'coff', '-i', original, '-o', resources)
    # The linker embeds the output filename in the GPU-selection export table.
    entry = work/'player-entry.exe'
    run(cxx, '-std=c++17', '-O2', '-static', '-municode', '-mwindows', '-Wl,--no-insert-timestamp',
        NATIVE/'player-entry.cpp', resources, '-o', entry)
    if entry.resolve() != destination.resolve():
        shutil.copyfile(entry, destination)


SOFTWARE_RENDERER = ('opengl32.dll', 'libgallium_wgl.dll')


def software_renderer(folder, downloads, given=None, offline=False):
    """Put Mesa's llvmpipe OpenGL (opengl32.dll and libgallium_wgl.dll) in FOLDER/game/software and
    its licence in FOLDER/licenses. Accept only complete pairs pinned in release.lock.json.
    An explicit input overrides the previous kit's DLLs, including on a rebuild. The launcher places them
    beside the player only when Pod Programs > Display > Renderer is Software (launcher/renderer.go)."""
    pin = json.loads((ROOT/'release.lock.json').read_text())['mesa_llvmpipe']
    wanted = {Path(member).name: sha for member, sha in pin['files'].items()}
    def hashes(source):
        return {name: digest(source/name) for name in SOFTWARE_RENDERER if (source/name).is_file()}

    game = folder/'game'/'software'
    source = given if given is not None else game
    if hashes(source) not in (wanted, pin['srgb']['files']):
        if given is not None:
            raise ValueError(f'{given} does not contain a pinned Mesa DLL pair (--software-renderer)')
        source = None
    if source is None:
        if offline:
            raise ValueError('Software rendering needs the pinned '+', '.join(wanted)+' (--software-renderer)')
        archive = downloads/pin['url'].rsplit('/', 1)[1]
        if not archive.is_file() or digest(archive) != pin['sha256']:
            print(f'== Downloading {archive.name}', flush=True)
            downloads.mkdir(parents=True, exist_ok=True)
            part = archive.with_name(archive.name+'.part')
            from urllib.request import Request, urlopen
            with urlopen(Request(pin['url'], headers={'User-Agent': 'reincomp-build'})) as response, part.open('wb') as out:
                shutil.copyfileobj(response, out)
            if digest(part) != pin['sha256']:
                part.unlink()
                raise ValueError(f'{archive.name} is not the Mesa build pinned in release.lock.json')
            part.replace(archive)
        # bsdtar (Windows 10's tar.exe, macOS's tar) reads 7-Zip archives.
        unpacked = downloads/'mesa-llvmpipe'
        shutil.rmtree(unpacked, ignore_errors=True)
        unpacked.mkdir(parents=True)
        run('tar', '-xf', archive, '-C', unpacked, *pin['files'])
        source = unpacked/Path(next(iter(pin['files']))).parent
        if hashes(source) != wanted:
            raise ValueError('The Mesa archive does not hold the pinned '+', '.join(wanted))
    if source.resolve() != game.resolve():
        game.mkdir(parents=True, exist_ok=True)
        for name in wanted:
            shutil.copy2(source/name, game/name)
    (folder/'licenses').mkdir(parents=True, exist_ok=True)
    shutil.copy2(ROOT/'third_party/mesa/LICENSE.txt', folder/'licenses/LICENSE.mesa.txt')
    return game


def prepare(a, folder, work, server, deps, pods, bunker, cxx):
    if digest(a.master) != MASTER_HASH:
        raise ValueError(f'Expected the original Global {MASTER} ({MASTER_HASH})')
    if a.assets.suffix.lower() not in ('.7z','.zip') or not a.assets.is_file():
        raise ValueError('--assets requires a resource dump in .7z or .zip format')
    data = folder/'data'
    game = folder/'game'
    for path in (data, game, folder/'server'):
        path.mkdir(parents=True, exist_ok=True)
    for name in ('FirebaseCppApp-9_6_0.dll','grpc_csharp_ext.x64.dll'):
        shutil.copy2(deps/name, game/name)
    for name, path in a.upscaler_runtimes.items():
        shutil.copy2(path, game/name)
    shutil.copytree(deps/'angle', game/'angle', dirs_exist_ok=True)
    shutil.copytree(deps/'licenses', folder/'licenses', dirs_exist_ok=True)
    shutil.copy2(ROOT/'LICENSE', folder/'licenses/LICENSE.reincomp.txt')
    for name in ('fidelityfx-api', 'vulkan-headers'):
        shutil.copy2(ROOT/'third_party'/name/'LICENSE.txt', folder/'licenses'/('LICENSE.'+name+'.txt'))
    shutil.copy2(ROOT/'third_party/fidelityfx-api/LICENSE-runtime.txt', folder/'licenses/LICENSE.fidelityfx-runtime.txt')
    if 'DlssBridge.dll' in a.upscaler_runtimes:
        shutil.copy2(ROOT/'third_party/dlss/LICENSE.txt', folder/'licenses/LICENSE.nvidia-dlss.txt')
    software_renderer(folder, work/'downloads', getattr(a, 'software_renderer', None), getattr(a, 'no_download', False))
    shutil.copy2(ROOT/'THIRD-PARTY.md', folder/'licenses/THIRD-PARTY.md')
    shutil.copytree(pods,folder/'pods',dirs_exist_ok=True)
    python = folder/'pods/python/python.exe'
    packages = folder/'pods/packages'
    if not (packages/'UnityPy').is_dir():
        if sys.version_info[:2] != (3,12) or sys.maxsize <= 2**32 or os.name != 'nt':
            raise ValueError('Use 64-bit Windows Python 3.12 to install the packaged converter')
        run(sys.executable, '-m', 'pip', 'install', *(['--no-index'] if a.no_download else []),
            '--no-compile', '--target', packages, 'UnityPy==1.25.4')
    run(python, '-I', '-c', 'import UnityPy; from UnityPy.export.Texture2DConverter import parse_image_data')
    run(python, '-IB', NATIVE/'prepare-common-strings.py', game/'unity-common-strings.json')
    for name in ('desktop_services.py','desktop_display.py','desktop_bundles.py','desktop_shader.py','octo_cache.py',
                 'resource_setup.py','resource-setup.html','resource-setup.css'):
        shutil.copy2(NATIVE/name,game/name)
    go = a.go or shutil.which('go')
    if not go:
        raise ValueError('Install Go or provide --go to compile the launcher, Bunker server and Archive helper')
    server_source = archive_server_source(a, bunker, work, go)
    prepare_windows_pod_files(folder/'pods',server_source.parent,offline=a.no_download)
    run(python, '-IB', folder/'pods/app/pod_template_cache.py')
    shutil.copy2(a.master, data/'original-master.bin.e')
    patched = work/MASTER
    run(python,'-I','-X','utf8',folder/'pods/app/patcher/patch_masterdata.py','--input',a.master,'--output',patched)
    shutil.copy2(patched, data/'import-master.bin.e')
    imported = data/'assets'
    receipt = work/'imported-assets.json'
    source = {'master':digest(patched), 'archive':digest(a.assets), 'server':digest(server)}
    revision = imported/'assets/revisions/0'
    installed = imported/'assets/release'/MASTER
    if (not receipt.is_file() or json.loads(receipt.read_text())!=source or
            not any((revision/name).is_file() for name in ('list.bin','android/list.bin')) or
            not installed.is_file() or digest(installed)!=source['master']):
        run(server,'import','-assets',imported,'-dump',a.assets,'-master',patched)
        receipt.write_text(json.dumps(source))
    notices = imported/'notices/notices.zip'
    notices.parent.mkdir(parents=True,exist_ok=True)
    if a.notices:
        shutil.copy2(a.notices,notices)
    else:
        from portable_inputs import NOTICES, download
        pinned = work/NOTICES[0]
        if a.no_download and (not pinned.is_file() or digest(pinned)!=NOTICES[1]):
            raise ValueError('Offline builds require --notices or the pinned public pack in the build cache')
        shutil.copyfile(download(work,NOTICES),notices)
    with zipfile.ZipFile(notices) as z:
        if not json.loads(z.read('notices.json'))['notices']:
            raise ValueError('Empty notice pack')
    patch = module('bunker_game_patch',bunker/'android/tools/game_patch.py')
    with zipfile.ZipFile(a.apk) as z:
        metadata = z.read('assets/bin/Data/Managed/Metadata/global-metadata.dat')
        image = z.read('lib/arm64-v8a/libil2cpp.so')
    profile = patch.identify(image,metadata,'global')
    (work/'global-metadata.dat').write_bytes(patch.patch_metadata(metadata,profile,30000))
    patched_lib = work/'il2cpp-bunker.so'
    patched_lib.write_bytes(patch_runtime_library(patch.patch_library(image,profile,30000),bunker,work,cxx))
    del image
    # Embed the same original data and the same Bunker endpoint literals as the APK build.
    run(python,'-I',NATIVE/'package_assets.py',a.apk,folder,work/'global-metadata.dat')
    player = a.unity_player
    if not player:
        player = Path(os.environ.get('ProgramFiles','C:/Program Files'))/'Unity/Hub/Editor/2019.4.29f1/Editor/Data/PlaybackEngines/WindowsStandaloneSupport/Variations/win64_nondevelopment_il2cpp'
    for name, destination, sha in UNITY_FILES:
        if not (player/name).is_file() or digest(player/name) != sha:
            raise ValueError(f'Need Unity 2019.4.29f1 Windows IL2CPP release {name}. Set --unity-player to its directory.')
        (game/destination).parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(player/name, game/destination)
    build_player_entry(cxx, player/'WindowsPlayer.exe', game/'WindowsPlayer.exe', work)
    env = os.environ.copy()
    if a.no_download:
        env.update(GOPROXY='off', GOTOOLCHAIN='local')
    packaged_server = folder/'server/bunker-server.exe'
    if a.unpinned_server:
        shutil.copy2(server, packaged_server)
    else:
        build_windows_server(go, server_source, work, packaged_server, env)
    build_archive_helper(go, server_source, work, game, env)
    run(cxx, '-std=c++17', '-O2', '-static', '-municode', '-mwindows', NATIVE/'resource-window.cpp',
        ROOT/'host/bunker_view.cpp', '-lole32', '-luuid', '-lcomdlg32', '-lshell32', '-o', game/'resource-window.exe')
    if a.launcher:
        shutil.copy2(a.launcher,folder/'reincomp.exe')
    else:
        run(go,'build','-trimpath','-ldflags=-H=windowsgui','-o',folder/'reincomp.exe','.',cwd=ROOT/'launcher')
    run(python,'-I',NATIVE/'brand-player.py','--version',(ROOT/'launcher/VERSION').read_text().strip(),
        a.apk,game/'WindowsPlayer.exe',folder/'reincomp.exe')
    return patched_lib
