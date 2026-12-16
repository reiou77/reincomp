"""Build and publish a reincomp desktop release.

    python release/desktop.py check 0.6.1
    python release/desktop.py notes 0.6.1
    python release/desktop.py build 0.6.1
    python release/desktop.py tested 0.6.1 windows linux
    python release/desktop.py pack 0.6.1
    python release/desktop.py publish 0.6.1 [--files <folder>]

notes  Print this version's GitHub release notes with wrapped prose joined.
check  The versions agree before anything is built: launcher/VERSION is the new
       version and has no tag yet, bunker.lock.json names the Bunker release to
       ship and its commit, the checkout is clean, and release.lock.json still
       describes the previous release, whose kit is downloaded and checked.
build  The Windows player is built from source with build/portable.py's steps
       in release mode: the previous release's kit with every project-owned file
       rebuilt from this checkout and the pinned Bunker release, linked into the
       EXE the web builder would make. The kit and the launcher are checked
       (check_player.py) and report.json names every file that differs from the
       previous release, with the EXE's SHA-256 and size. With --native TOOLS
       the EXE is compiled by the native tools recompiler/native/build_tools.py
       made, without Edge. It is meant to be the browser's EXE to the byte;
       releases keep the browser build until a native one has matched it.

tested Record that the in-game tests passed: windows for the built EXE, linux
       for <work>/<version>/linux-release.json and the tar it names under linux/.
       Each record holds the tested file's SHA-256, so a later rebuild is not
       taken for the tested one.
pack   On the release machine, from the tested files: the private runtime pack,
       the browser kit's zip, the Linux tar and release.json in
       <work>/<version>/publish, and the new pins written into release.lock.json
       and bunker.lock.json. Commit the pins with the changelog's section.
publish Anywhere with git and a GitHub CLI signed in as the repositories' owner,
       from the publish folder (copy it there): the runtime to the private
       repository, main and the tag, the kit to the Bunker release, the Linux
       tar to the reincomp release, the web builder's pins to Bunker, the site
       deploy, and a check of the live site. Each step sees what is already
       done and skips it, so a failed publish can be run again.

Machine paths (APK, master, Unity, LLVM, Go, Node, Edge, MinGW; Edge is not
needed with --native) come from release/machine.json (kept on the release
machine; see machine.example.json), or from the file given with --machine.
Work goes to <work>/<version>, which must not exist yet: every release starts
clean.
"""
import argparse
import copy
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import time
import urllib.request
from zipfile import ZIP_DEFLATED, ZipFile

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT/'build'), str(ROOT/'build/native_player'), str(ROOT/'recompiler/web')]

TOOLS = ('apk', 'master', 'unity_player', 'llvm', 'cxx', 'go', 'node', 'edge')
# The web builder's Pages workflow reads the prepared Windows runtime from this private repository.
RUNTIME_REPOSITORY = 'veritr1x/reincomp-private-archive'
# A release commit may change only these after the build: the pins pack writes and the changelog.
RELEASE_FILES = {'release.lock.json', 'bunker.lock.json', 'CHANGELOG.md'}


def read(path):
    return json.loads(Path(path).read_bytes())


def git(*args, cwd=ROOT):
    result = subprocess.run(['git', '-C', str(cwd), *args], capture_output=True, text=True)
    if result.returncode:
        # A checkout made over an elevated SSH session belongs to Administrators,
        # and git refuses it to the user a scheduled task runs as.
        raise SystemExit(f'git {" ".join(args)} failed:\n{result.stderr.strip()}')
    return result.stdout.strip()


def write(path, value):
    Path(path).write_bytes((json.dumps(value, indent=2) + '\n').encode())


def sha256(path):
    with Path(path).open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def log(message):
    print(time.strftime('%H:%M:%S'), message, flush=True)


def machine(path, tools_needed=TOOLS):
    """The release machine's tools, each checked to exist."""
    config = read(path)
    tools = {}
    for name in tools_needed:
        value = config.get(name)
        if not value:
            raise SystemExit(f'{path} names no {name}')
        if '*' in value:
            found = sorted(Path(value).parent.glob(Path(value).name))
            if len(found) != 1:
                raise SystemExit(f'{name}: expected one match for {value}, found {len(found)}')
            value = found[0]
        value = Path(value)
        if not value.exists():
            raise SystemExit(f'{name} not found: {value}')
        tools[name] = value.resolve()
    tools['work'] = Path(config.get('work', 'build-output/releases')).resolve()
    if config.get('software_renderer'):
        tools['software_renderer'] = Path(config['software_renderer']).resolve()
    # Compiled shards of the native EXE build, shared by every release built here.
    tools['shards'] = Path(config.get('shards') or tools['work']/'native-shards').resolve()
    tools['jobs'] = int(config.get('jobs', min(8, os.cpu_count() or 2)))
    return tools


def check(version):
    """Return the release's facts, or stop with what is wrong."""
    problems = []
    if not re.fullmatch(r'\d+\.\d+\.\d+', version):
        raise SystemExit('Give the version as X.Y.Z')
    if (ROOT/'launcher/VERSION').read_text().strip() != version:
        problems.append(f'launcher/VERSION is {(ROOT/"launcher/VERSION").read_text().strip()}, not {version}: bump it first '
                        '(the launcher embeds it)')
    if git('tag', '--list', 'v'+version):
        problems.append(f'v{version} is already tagged')
    if git('status', '--porcelain', '--untracked-files=no'):
        problems.append('the checkout has uncommitted changes')
    bunker = read(ROOT/'bunker.lock.json')['bunker']
    remote = subprocess.run(['git', 'ls-remote', bunker['repository'], f'refs/tags/{bunker["release"]}^{{}}',
                             f'refs/tags/{bunker["release"]}'], capture_output=True, text=True)
    commits = {line.split()[1]: line.split()[0] for line in remote.stdout.splitlines()}
    tagged = commits.get(f'refs/tags/{bunker["release"]}^{{}}') or commits.get(f'refs/tags/{bunker["release"]}')
    if tagged != bunker['commit']:
        problems.append(f'bunker.lock.json pins {bunker["release"]} at {bunker["commit"]}, but the tag is at {tagged}')
    portable = read(ROOT/'release.lock.json')['portable']
    kit = bunker['browserKit']['file']
    previous = re.fullmatch(r'bunker-windows-browser-(.+)-reincomp-(.+)\.zip', kit)
    if not previous:
        problems.append('bunker.lock.json browserKit does not name a release kit: ' + kit)
    elif not git('tag', '--list', 'v'+previous[2]):
        problems.append(f'the previous kit is reincomp {previous[2]}, which has no tag')
    if problems:
        raise SystemExit('Not ready to build:\n- ' + '\n- '.join(problems))
    return {'version': version, 'commit': git('rev-parse', 'HEAD'), 'bunker': bunker['release'].removeprefix('v'),
            'bunkerCommit': bunker['commit'], 'previous': {'reincomp': previous[2], 'bunker': previous[1], 'kit': kit,
            'exeSHA256': portable['sha256']}}


def set_aside(out):
    """Move a stopped build's folder out of the way; the new build still starts from an empty one."""
    stopped = out.with_name(f'{out.name}.stopped-{time.strftime("%Y%m%d-%H%M%S")}')
    out.rename(stopped)
    return stopped


def adopt_shards(stopped, shared):
    """The shards a stopped build kept in its own folder (builds before the shared cache did),
    moved into the shared cache. Only objects of the same tools, kit plan and semantics are
    used: each folder in the cache is named by them. A folder the cache already has is left."""
    own = stopped/'work/native/shards'
    moved = []
    for generation in sorted(own.iterdir()) if own.is_dir() else ():
        if generation.is_dir() and not (shared/generation.name).exists():
            shared.mkdir(parents=True, exist_ok=True)
            shutil.move(generation, shared/generation.name)
            moved.append(generation.name)
    return moved


DLSS_BRIDGE_SOURCES = ('build/native_player/dlss-bridge.cpp', 'build/native_player/dlss-bridge.h', 'build/dlss_bridge.py')


def build(version, tools, native=None, check_shards=0, resume=False):
    facts = check(version)
    out = tools['work']/version
    stopped = None
    if out.exists():
        if not (native and resume):
            raise SystemExit(f'{out} exists: every release starts from an empty folder')
        stopped = set_aside(out)
        log(f'Stopped build moved to {stopped}')
    out.mkdir(parents=True)
    work = out/'work'
    from types import SimpleNamespace
    from generate_abi import generate
    from native_release import MASTER_HASH, prepare_windows_pod_files, software_renderer
    from portable_host import build_go, build_native, dependencies, prepare_site, public_bunker, run
    from portable_inputs import digest, prepare
    from check_player import check_kit, check_windowed
    if digest(tools['master']) != MASTER_HASH:
        raise SystemExit('Expected the original Global master 20240404193219.bin.e')
    a = SimpleNamespace(**{name: tools.get(name) for name in TOOLS}, unity_symbols=None, jobs=tools['jobs'])
    log(f'reincomp {version} on Bunker {facts["bunker"]} from {facts["commit"][:12]}; previous {facts["previous"]["reincomp"]}')
    log('ABI from the APK and the Unity player')
    abi = work/'generated/abi'
    generate(a.apk, a.unity_player, a.llvm, abi, None)
    log('Previous kit ' + facts['previous']['kit'])
    site = prepare(work)
    windows = site/'windows'
    log('Bunker ' + facts['bunker'])
    bunker = public_bunker(work)
    release = work/'release'
    dependencies(windows, release)
    # An explicit pinned pair takes precedence over the previous kit's Mesa.
    software_renderer(release, work/'downloads', tools.get('software_renderer'))
    log('Go: Bunker server, archive helper, launcher')
    build_go(bunker, work, a.go, release/'game')
    check_windowed((work/'launcher.exe').read_bytes())
    prepare_windows_pod_files(release/'pods', bunker)
    log('Native: host objects, player DLLs, adapter')
    build_native(a, work, bunker, release, abi)
    # DlssBridge.dll needs MSVC, so the previous kit's copy is kept unless cl is on PATH; a bridge
    # whose source changed since the previous release must be rebuilt, or DLSS would not open.
    if shutil.which('cl'):
        log('DLSS bridge (MSVC)')
        run(sys.executable, ROOT/'build/dlss_bridge.py', '--out', release/'game', '--work', work/'dlss-bridge')
    elif subprocess.run(['git', 'diff', '--quiet', 'v' + facts['previous']['reincomp'], '--', *DLSS_BRIDGE_SOURCES],
                        cwd=ROOT).returncode:
        raise SystemExit('The DLSS bridge changed since the previous release: build from a Visual Studio x64 '
                         'developer prompt (vcvars64.bat) so DlssBridge.dll is rebuilt')
    log('Kit')
    report = prepare_site(a, work, windows, bunker, release, verify=False)
    check_kit(windows)
    exe = out/'Nier Reincarnation.exe'
    if native:
        log('EXE (native tools)')
        shared = tools.get('shards') or work/'native/shards'
        if stopped and adopt_shards(stopped, shared):
            log(f'Moved the stopped build\'s compiled shards to {shared}')
        run(a.node, ROOT/'build/portable_native.mjs', site, a.apk, a.master, exe, native, a.jobs, 'new',
            '--work', work/'native', '--shards', shared, '--check', check_shards)
    else:
        log('EXE (browser link)')
        run(a.node, ROOT/'build/portable_web.cjs', site, a.apk, a.master, exe, a.edge, a.jobs, 'new')
    facts.update(exe={'sha256': digest(exe), 'size': exe.stat().st_size}, exeBuilder='native' if native else 'browser',
                 kitManifestSHA256=digest(windows/'kit.json'), **report)
    (out/'report.json').write_text(json.dumps(facts, indent=2) + '\n')
    summary(facts)
    return facts


def summary(facts):
    print(f'\nreincomp {facts["version"]} on Bunker {facts["bunker"]}, against {facts["previous"]["reincomp"]}:')
    for kind in ('changed', 'added', 'removed'):
        names = facts.get(kind) or []
        print(f'  {kind} player files ({len(names)}):', *names[:60], sep='\n    ' if names else ' ')
        if len(names) > 60:
            print(f'    ... and {len(names) - 60} more (report.json)')
    print(f'  rebuilt link objects that changed ({len(facts.get("hostObjects", {}))}):',
          *sorted(facts.get('hostObjects', {})), sep='\n    ')
    print(f'  EXE SHA-256 {facts["exe"]["sha256"]}, {facts["exe"]["size"]:,} bytes')


def linux_pin(out, version, bunker):
    """The Linux runtime's pin, checked against the tar it names."""
    pin = read(out/'linux-release.json')
    asset = f'reincomp-linux-x86_64-{version}.tar.gz'
    if pin.get('reincompVersion') != version or pin.get('bunkerVersion') != bunker or pin.get('asset') != asset:
        raise SystemExit(f'linux-release.json is not reincomp {version} on Bunker {bunker} ({asset})')
    tar = out/'linux'/asset
    if not tar.is_file() or tar.stat().st_size != pin['size'] or sha256(tar) != pin['sha256']:
        raise SystemExit(f'{tar} is missing or differs from linux-release.json')
    return pin, tar


def tested(version, out, platforms):
    report = read(out/'report.json')
    record = read(out/'tested.json') if (out/'tested.json').exists() else {}
    when = time.strftime('%Y-%m-%dT%H:%M:%S%z')
    if 'windows' in platforms:
        exe = sha256(out/'Nier Reincarnation.exe')
        if exe != report['exe']['sha256']:
            raise SystemExit('The EXE differs from the one report.json names')
        record['windows'] = {'exeSHA256': exe, 'at': when}
    if 'linux' in platforms:
        pin, _ = linux_pin(out, version, report['bunker'])
        record['linux'] = {'sha256': pin['sha256'], 'at': when}
    write(out/'tested.json', record)
    print(json.dumps(record, indent=2))


def player_members(previous, report):
    """Pinned player files: those pinned before or changed now, as the new build holds them."""
    members = report['members']
    names = (set(previous) | set(report.get('changed', ())) | set(report.get('added', ()))) - set(report.get('removed', ()))
    return {name: members[name] for name in sorted(names) if name in members}


def new_pins(release_lock, bunker_lock, report, runtime_digest, kit, linux):
    """release.lock.json and bunker.lock.json for the new release."""
    release_lock, bunker_lock = copy.deepcopy(release_lock), copy.deepcopy(bunker_lock)
    # The optional companion must be packed and tested against this exact
    # version. Never carry over the previous release's JP player.
    release_lock.pop('jp', None)
    portable = release_lock['portable']
    portable.update(bunkerVersion=report['bunker'], sha256=report['exe']['sha256'], size=report['exe']['size'],
                    runtimeManifestSHA256=runtime_digest, playerMembers=player_members(portable['playerMembers'], report))
    # The kit's own link manifest holds the rebuilt link objects' digests.
    portable['hostObjects'] = {}
    release_lock['linuxRuntime'] = {key: linux[key] for key in ('bunkerVersion', 'asset', 'sha256', 'size')}
    bunker_lock['bunker']['browserKit'] = dict(kit)
    return release_lock, bunker_lock


def pack(version, out):
    from prepare_runtime_pack import prepare
    from check_player import check_kit
    report = read(out/'report.json')
    if report['version'] != version:
        raise SystemExit(f'report.json is reincomp {report["version"]}')
    if git('rev-parse', 'HEAD') != report['commit'] or git('status', '--porcelain', '--untracked-files=no'):
        raise SystemExit(f'Check out the built commit {report["commit"][:12]} with no changes: pack writes the pins there')
    exe = out/'Nier Reincarnation.exe'
    kit_dir = out/'work/site/windows'
    linux, tar = linux_pin(out, version, report['bunker'])
    record = read(out/'tested.json') if (out/'tested.json').exists() else {}
    if record.get('windows', {}).get('exeSHA256') != report['exe']['sha256'] or sha256(exe) != report['exe']['sha256']:
        raise SystemExit('The built EXE has no passed in-game test: run it, then `tested <version> windows`')
    if record.get('linux', {}).get('sha256') != linux['sha256']:
        raise SystemExit('The Linux runtime has no passed test: run it, then `tested <version> linux`')
    check_kit(kit_dir)
    manifest = read(kit_dir/'kit.json')
    if manifest.get('reincompVersion') != version or manifest.get('bunkerVersion') != report['bunker']:
        raise SystemExit('The kit names another release')
    publish_dir = out/'publish'
    if publish_dir.exists():
        raise SystemExit(f'{publish_dir} exists: remove it to pack again')
    publish_dir.mkdir()
    log('Runtime pack')
    runtime_digest = prepare(exe, report['exe']['sha256'], kit_dir/'kit.json', publish_dir/'runtime')
    log('Kit archive')
    kit_zip = publish_dir/f'bunker-windows-browser-{report["bunker"]}-reincomp-{version}.zip'
    with ZipFile(kit_zip, 'x', compression=ZIP_DEFLATED, compresslevel=5) as archive:
        for name in sorted(['kit.json', *manifest['files']]):
            archive.write(kit_dir/name, name)
    kit = {'file': kit_zip.name, 'sha256': sha256(kit_zip)}
    log('Linux runtime')
    shutil.copyfile(tar, publish_dir/tar.name)
    release_lock, bunker_lock = new_pins(read(ROOT/'release.lock.json'), read(ROOT/'bunker.lock.json'),
                                         report, runtime_digest, kit, linux)
    bunker = bunker_lock['bunker']
    release = {'version': version, 'commit': report['commit'], 'bunker': report['bunker'],
               'bunkerRelease': bunker['release'], 'bunkerRepository': bunker['repository'],
               'exe': report['exe'], 'runtimeManifestSHA256': runtime_digest, 'kit': kit, 'linux': linux}
    write(publish_dir/'release.json', release)
    write(ROOT/'release.lock.json', release_lock)
    write(ROOT/'bunker.lock.json', bunker_lock)
    print(json.dumps(release, indent=2))
    print(f'\nCommit release.lock.json, bunker.lock.json and the changelog\'s "## {version}" section, then publish '
          f'from {publish_dir} (copy it to a machine with the GitHub CLI if this one has none).')


def repository(url):
    match = re.search(r'github\.com[/:]([^/]+/[^/]+?)(?:\.git)?/?$', url)
    if not match:
        raise SystemExit(f'Not a GitHub repository: {url}')
    return match[1]


def gh(*args, check=True):
    try:
        result = subprocess.run(['gh', *args], capture_output=True, text=True)
    except FileNotFoundError:
        raise SystemExit('publish needs the GitHub CLI (gh), signed in as the repositories\' owner') from None
    if check and result.returncode:
        raise SystemExit(f'gh {" ".join(args[:3])} failed:\n{(result.stderr or result.stdout).strip()}')
    return result


def asset_state(assets, name, sha):
    """'upload', 'present', or stop when the release holds another file of that name."""
    for asset in assets:
        if asset['name'] == name:
            if asset.get('digest') == 'sha256:' + sha:
                return 'present'
            raise SystemExit(f'{name} is already on the release with another digest ({asset.get("digest")}): '
                             'remove it there to replace it')
    return 'upload'


def upload(repo, tag, path, sha):
    assets = json.loads(gh('api', f'repos/{repo}/releases/tags/{tag}').stdout)['assets']
    if asset_state(assets, path.name, sha) == 'present':
        log(f'{path.name} is already on {repo} {tag}')
        return
    log(f'Uploading {path.name} to {repo} {tag}')
    gh('release', 'upload', tag, '-R', repo, str(path))
    assets = json.loads(gh('api', f'repos/{repo}/releases/tags/{tag}').stdout)['assets']
    if asset_state(assets, path.name, sha) != 'present':
        raise SystemExit(f'{path.name} did not arrive on {repo} {tag}')


def release_notes(text, version):
    """Keep the version heading. GitHub displays each newline in prose as a hard break."""
    heading = re.compile(rf'^## {re.escape(version)}(?:\s|$)')
    block = re.compile(r'^\s*(?:[#>|]|[-=*_]{3,}\s*$)')
    item = re.compile(r'^\s*(?:[-*+]|1[.)])\s')
    numbered = re.compile(r'^\s*\d+[.)]\s')
    lines, fence, prose = [], '', False
    for line in text.splitlines():
        marker = re.match(r'^\s*(```+|~~~+)', line)
        if marker or fence:
            if not fence:
                fence = marker[1]
            elif line.strip().startswith(fence) and set(line.strip()) == {fence[0]}:
                fence = ''
            if lines:
                lines.append(line)
            prose = False
            continue
        if not lines and not heading.match(line):
            continue
        if lines and line.startswith('## '):
            break
        # An indented line can continue a nested bullet, or start a code block after a blank.
        code = not prose and line.startswith(('    ', '\t'))
        # A number like "2099." can end a wrapped sentence. Only "1." or
        # "1)" starts a numbered list in the middle of a paragraph.
        next_item = item.match(line) or (lines and numbered.match(lines[-1]) and numbered.match(line))
        if prose and line.strip() and not block.match(line) and not next_item:
            lines[-1] += ' ' + line.lstrip()
        else:
            lines.append(line)
        prose = bool(line.strip()) and not (code or block.match(line) or line.endswith(('  ', '\\')))
    return '\n'.join(lines).strip()


def check_files(files, release):
    """Every file publish sends, checked against release.json."""
    runtime = files/'runtime'
    if sha256(runtime/'runtime.json') != release['runtimeManifestSHA256']:
        raise SystemExit('runtime/runtime.json differs from release.json')
    manifest = read(runtime/'runtime.json')
    if manifest['sourceExeSHA256'] != release['exe']['sha256']:
        raise SystemExit('The runtime pack is from another EXE')
    for number, part in enumerate(manifest['parts'], 1):
        path = runtime/f'runtime.part{number:03d}'
        if not path.is_file() or path.stat().st_size != part['size'] or sha256(path) != part['sha256']:
            raise SystemExit(f'{path.name} is missing or damaged')
    for path, sha in ((files/release['kit']['file'], release['kit']['sha256']),
                      (files/release['linux']['asset'], release['linux']['sha256'])):
        if not path.is_file() or sha256(path) != sha:
            raise SystemExit(f'{path.name} is missing or differs from release.json')
    if 'jp' in release:
        from jp_pages import check_files as check_jp
        check_jp(files, release['jp'])


def check_checkout(release):
    """The checkout is the built commit plus the release's pins and changelog, nothing else."""
    version = release['version']
    problems = []
    if git('status', '--porcelain', '--untracked-files=no'):
        problems.append('the checkout has uncommitted changes')
    if (ROOT/'launcher/VERSION').read_text().strip() != version:
        problems.append(f'launcher/VERSION is not {version}')
    if not release_notes((ROOT/'CHANGELOG.md').read_text(encoding='utf-8'), version):
        problems.append(f'CHANGELOG.md has no "## {version}" section (the release notes come from it)')
    subprocess.run(['git', '-C', str(ROOT), 'fetch', '-q', 'origin'], check=False)
    if subprocess.run(['git', '-C', str(ROOT), 'merge-base', '--is-ancestor', release['commit'], 'HEAD']).returncode:
        problems.append(f'HEAD does not contain the built commit {release["commit"][:12]}')
    else:
        extra = set(git('diff', '--name-only', release['commit'], 'HEAD').split()) - RELEASE_FILES
        if extra:
            problems.append('changed since the build (rebuild to ship them): ' + ', '.join(sorted(extra)))
    portable = read(ROOT/'release.lock.json')
    pins = (portable['portable']['sha256'] == release['exe']['sha256']
            and portable.get('jp') == release.get('jp')
            and portable['portable']['runtimeManifestSHA256'] == release['runtimeManifestSHA256']
            and portable['linuxRuntime']['sha256'] == release['linux']['sha256']
            and read(ROOT/'bunker.lock.json')['bunker']['browserKit'] == release['kit'])
    if not pins:
        problems.append('the committed pins are not the ones pack wrote')
    tag = git('tag', '--list', 'v'+version)
    if tag and git('rev-parse', f'v{version}^{{commit}}') != git('rev-parse', 'HEAD'):
        problems.append(f'v{version} is tagged on another commit')
    if subprocess.run(['git', '-C', str(ROOT), 'merge-base', '--is-ancestor', 'origin/main', 'HEAD']).returncode:
        problems.append('HEAD does not contain origin/main: merge it first')
    if problems:
        raise SystemExit('Not ready to publish:\n- ' + '\n- '.join(problems))


def clone(repo, folder):
    if folder.exists():
        shutil.rmtree(folder)
    subprocess.run(['git', 'clone', '-q', '--depth', '1', f'https://github.com/{repo}.git', str(folder)], check=True)
    # Commits carry the release checkout's identity.
    for key in ('user.name', 'user.email'):
        git('config', key, git('config', key), cwd=folder)


def publish_runtime(files, release):
    folder = files/'runtime-repo'
    clone(RUNTIME_REPOSITORY, folder)
    if sha256(folder/'runtime.json') == release['runtimeManifestSHA256']:
        log('The runtime is already in the private repository')
    else:
        log('Runtime to the private repository')
        for old in folder.glob('runtime.part*'):
            old.unlink()
        for path in (files/'runtime').iterdir():
            shutil.copyfile(path, folder/path.name)
        git('add', '-A', '--', '.', cwd=folder)
        git('commit', '-q', '-m', f'Stage the verified Windows runtime for reincomp {release["version"]}', cwd=folder)
        git('push', '-q', 'origin', 'HEAD:main', cwd=folder)
    return git('rev-parse', 'HEAD', cwd=folder)


def web_pins(release, revision):
    windows = {'bunkerVersion': release['bunker'], 'kitAsset': release['kit']['file'], 'runtimeRevision': revision,
               'runtimeManifestSHA256': release['runtimeManifestSHA256'], 'kitArchiveSHA256': release['kit']['sha256']}
    if 'jp' in release:
        from jp_pages import feed
        windows['jp'] = feed(release['jp'])
    linux = {'reincompVersion': release['version'], **{key: release['linux'][key] for key in
             ('bunkerVersion', 'asset', 'sha256', 'size')}}
    return windows, linux


def wait_for(what, test, seconds, every=20):
    deadline = time.monotonic() + seconds
    while True:
        value = test()
        if value:
            return value
        if time.monotonic() > deadline:
            raise SystemExit(f'Timed out waiting for {what}')
        time.sleep(every)


def publish_site(files, release, revision):
    bunker = repository(release['bunkerRepository'])
    latest = json.loads(gh('release', 'view', '-R', bunker, '--json', 'tagName').stdout)['tagName']
    if latest != release['bunkerRelease']:
        raise SystemExit(f'The site builds Bunker\'s latest release, {latest}, not {release["bunkerRelease"]}')
    folder = files/'bunker-repo'
    clone(bunker, folder)
    if 'jp' in release:
        from jp_pages import check_workers
        check_workers(folder/'web', release['jp'])
    windows, linux = web_pins(release, revision)
    write(folder/'web/windows-release.json', windows)
    write(folder/'web/linux-release.json', linux)
    if git('status', '--porcelain', cwd=folder):
        log('Web builder pins to Bunker')
        git('commit', '-q', '-am', f'Publish the Windows and Linux builders for reincomp {release["version"]}', cwd=folder)
        git('push', '-q', 'origin', 'HEAD:main', cwd=folder)
    head = git('rev-parse', 'HEAD', cwd=folder)
    started = time.strftime('%Y-%m-%dT%H:%M:%SZ', time.gmtime(time.time() - 60))
    log('Site deploy')
    gh('workflow', 'run', 'pages.yml', '-R', bunker)

    def run():
        runs = json.loads(gh('run', 'list', '-R', bunker, '-w', 'pages.yml', '-e', 'workflow_dispatch', '-L', '5',
                             '--json', 'databaseId,headSha,createdAt').stdout)
        return next((r['databaseId'] for r in runs if r['headSha'] == head and r['createdAt'] >= started), None)
    run_id = wait_for('the site deploy to start', run, 300, 10)
    if gh('run', 'watch', str(run_id), '-R', bunker, '--exit-status', check=False).returncode:
        raise SystemExit(f'The site deploy failed: https://github.com/{bunker}/actions/runs/{run_id}')
    owner, name = bunker.split('/')
    return f'https://{owner.lower()}.github.io/{name}/'


def live(site):
    def get(path):
        request = urllib.request.Request(f'{site}{path}?release={time.time_ns()}', headers={'Cache-Control': 'no-cache'})
        with urllib.request.urlopen(request, timeout=60) as response:
            return response.read()
    return get


def check_live(site, release):
    get = live(site)

    def current():
        version = json.loads(get('version.json'))
        return (version.get('version') == release['bunker'] and version.get('reincompVersion') == release['version']
                and version.get('jp') == web_pins(release, '')[0].get('jp')
                and version.get('windowsRuntime') == release['runtimeManifestSHA256']
                and version.get('linuxRelease', {}).get('sha256') == release['linux']['sha256'])
    wait_for('the live site to serve the release', current, 600, 30)
    if hashlib.sha256(get('windows/runtime/runtime.json')).hexdigest() != release['runtimeManifestSHA256']:
        raise SystemExit('The live site serves another runtime manifest')
    kit = json.loads(get('windows/kit.json'))
    if kit.get('reincompVersion') != release['version'] or kit.get('bunkerVersion') != release['bunker']:
        raise SystemExit('The live site serves another kit')


def publish(version, files):
    release = read(files/'release.json')
    if release['version'] != version:
        raise SystemExit(f'{files} holds reincomp {release["version"]}')
    check_files(files, release)
    check_checkout(release)
    reincomp = repository(git('remote', 'get-url', 'origin'))
    bunker = repository(release['bunkerRepository'])
    tag = 'v' + version
    log(f'Publishing reincomp {version} on Bunker {release["bunker"]}')
    revision = publish_runtime(files, release)
    log(f'main and {tag} to {reincomp}')
    git('push', '-q', 'origin', 'HEAD:main')
    if not git('tag', '--list', tag):
        git('tag', '-a', tag, '-m', f'reincomp {version}')
    git('push', '-q', 'origin', tag)
    upload(bunker, release['bunkerRelease'], files/release['kit']['file'], release['kit']['sha256'])
    # The tag's Release workflow creates the release; its last job waits for the Linux tar and the site.
    wait_for(f'the {tag} release', lambda: gh('release', 'view', tag, '-R', reincomp, check=False).returncode == 0, 2400)
    upload(reincomp, tag, files/release['linux']['asset'], release['linux']['sha256'])
    if 'jp' in release:
        jp = release['jp']
        upload(bunker, release['bunkerRelease'], files/jp['browserKit']['file'], jp['browserKit']['sha256'])
        upload(reincomp, tag, files/jp['linuxRuntime']['asset'], jp['linuxRuntime']['sha256'])
        upload(reincomp, tag, files/jp['offline']['file'], jp['offline']['sha256'])
        from jp_pages import deploy
        deploy(reincomp, tag, jp, gh, wait_for, live)
    site = publish_site(files, release, revision)
    check_live(site, release)
    log(f'Live: {site} serves reincomp {version} on Bunker {release["bunker"]}. '
        f'The {tag} Release workflow finishes on its own: https://github.com/{reincomp}/actions')


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('stage', choices=('check', 'notes', 'build', 'tested', 'pack', 'publish'))
    parser.add_argument('version')
    parser.add_argument('platforms', nargs='*', choices=('windows', 'linux'), help='tested: what passed')
    parser.add_argument('--machine', type=Path, default=ROOT/'release/machine.json')
    parser.add_argument('--files', type=Path, help='publish: the publish folder pack made')
    parser.add_argument('--native', type=Path, metavar='TOOLS',
                        help='build: compile the EXE with the native tools in TOOLS (recompiler/native/build_tools.py) '
                             'instead of the browser; the browser build stays the release default')
    parser.add_argument('--check', type=int, default=0, metavar='N',
                        help='build --native: compare N shards, the player methods and the link with the browser tools')
    parser.add_argument('--resume', action='store_true',
                        help='build --native: set a stopped build\'s folder aside and start again; compiled shards come from the shared cache')
    a = parser.parse_args()
    if a.native and a.stage != 'build':
        parser.error('--native applies to build')
    if a.check and not a.native:
        parser.error('--check compares the native tools; add --native')
    if a.resume and not a.native:
        parser.error('--resume restarts a native build; add --native (a browser build always starts clean)')
    if a.stage == 'notes':
        notes = release_notes((ROOT/'CHANGELOG.md').read_text(encoding='utf-8'), a.version)
        if not notes:
            parser.error(f'CHANGELOG.md has no "## {a.version}" section')
        print(notes)
        return
    if a.stage == 'check':
        facts = check(a.version)
        print(json.dumps(facts, indent=2))
        return
    if sys.version_info < (3, 12):
        raise SystemExit('Run it with Python 3.12 or newer')
    if a.stage == 'publish':
        publish(a.version, (a.files or machine(a.machine, ())['work']/a.version/'publish').resolve())
        return
    if a.stage == 'tested':
        if not a.platforms:
            raise SystemExit('Name what passed: windows, linux or both')
        tested(a.version, machine(a.machine, ())['work']/a.version, a.platforms)
        return
    if os.name != 'nt':
        raise SystemExit('Build and pack on the Windows release machine')
    if a.stage == 'pack':
        pack(a.version, machine(a.machine, ())['work']/a.version)
        return
    if a.native:
        if not (a.native/'tools.json').is_file():
            raise SystemExit(f'{a.native} has no tools.json: build it with recompiler/native/build_tools.py')
        build(a.version, machine(a.machine, tuple(t for t in TOOLS if t != 'edge')), a.native.resolve(), a.check, a.resume)
    else:
        build(a.version, machine(a.machine))


if __name__ == '__main__':
    main()
