"""Build the portable Global or Japanese Windows EXE from the original APK and matching master."""
import argparse
import os
from pathlib import Path
import shutil
import sys

HERE = Path(__file__).resolve().parent
sys.path[:0] = [str(HERE), str(HERE/'native_player')]
from generate_abi import generate
from native_release import prepare_windows_pod_files
import game_regions
from portable_host import build_go, build_native, dependencies, prepare_site, public_bunker, run
from portable_inputs import PORTABLE, prepare


def executable(name, fallback=None):
    return shutil.which(name) or fallback


def main():
    unity = Path(os.environ.get('ProgramFiles','C:/Program Files'))/'Unity/Hub/Editor/2019.4.29f1/Editor/Data/PlaybackEngines/WindowsStandaloneSupport/Variations/win64_nondevelopment_il2cpp'
    edge = Path(os.environ.get('ProgramFiles(x86)','C:/Program Files (x86)'))/'Microsoft/Edge/Application/msedge.exe'
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--apk',type=Path,required=True)
    parser.add_argument('--master',type=Path,required=True)
    parser.add_argument('--unity-player',type=Path,default=unity,help='Unity 2019.4.29f1 win64_nondevelopment_il2cpp directory')
    parser.add_argument('--unity-symbols',type=Path,help='UnityPlayer_Win64_il2cpp_x64.pdb if installed separately')
    parser.add_argument('--out',type=Path,default=Path('build-output/portable'))
    parser.add_argument('--llvm',type=Path,default=Path('C:/Program Files/LLVM/bin'),help='directory containing llvm-pdbutil and llvm-undname')
    parser.add_argument('--cxx',type=Path,default=executable('g++','C:/mingw64/bin/g++.exe'))
    parser.add_argument('--go',type=Path,default=executable('go','C:/Program Files/Go/bin/go.exe'))
    parser.add_argument('--node',type=Path,default=executable('node','C:/Program Files/nodejs/node.exe'))
    parser.add_argument('--edge',type=Path,default=edge)
    parser.add_argument('--jobs',type=int,default=min(8,os.cpu_count() or 2))
    parser.add_argument('--development', action='store_true',
                        help='report a new output digest for local source changes instead of reproducing a published EXE')
    parser.add_argument('--native',type=Path,metavar='TOOLS',
                        help='compile with the native tools recompiler/native/build_tools.py made in TOOLS, without a browser')
    parser.add_argument('--check',type=int,default=0,metavar='N',
                        help='with --native: compare N shards, the player methods and the link with the browser tools')
    parser.add_argument('--shards', type=Path, help='with --native: persistent object cache keyed by the kit, APK and tools')
    a = parser.parse_args()
    if os.name != 'nt' or sys.maxsize <= 2**32 or sys.version_info < (3,12):
        parser.error('Use 64-bit Windows Python 3.12 or newer')
    if not 1 <= a.jobs <= 64:
        parser.error('--jobs must be between 1 and 64')
    if a.check and not a.native:
        parser.error('--check compares the native tools; add --native')
    if a.shards and not a.native:
        parser.error('--shards requires --native')
    if a.native:
        a.edge = None
    for name in ('apk','master','unity_player','llvm','cxx','go','node','edge','unity_symbols','native'):
        value = getattr(a,name)
        if value:
            if not value.exists():
                parser.error(f'Missing {name}: {value}')
            setattr(a,name,value.resolve())
    try:
        region = game_regions.check_pair(a.apk, a.master)
    except ValueError as e:
        parser.error(str(e))
    jp = region == 'jp'
    print('Building', game_regions.PROFILES[region]['label'], '3.7.1', flush=True)
    out = a.out.resolve()
    out.mkdir(parents=True,exist_ok=True)
    work = out/('work-jp' if jp else 'work')
    target = out/('Nier Reincarnation JP.exe' if jp else 'Nier Reincarnation.exe')
    if target.exists():
        parser.error('Output EXE already exists. Select a new --out directory.')
    abi = work/'generated/abi'
    generate(a.apk,a.unity_player,a.llvm,abi,a.unity_symbols)
    site = prepare(work, region)
    windows = site/('windows-jp' if jp else 'windows')
    bunker = public_bunker(work)
    release = work/'release'
    dependencies(windows,release)
    build_go(bunker,work,a.go,release/'game',region)
    prepare_windows_pod_files(release/'pods', bunker)
    build_native(a,work,bunker,release,abi)
    # The pinned SDK is the common base. Its host and player member hashes
    # describe Global only. JP has its own final hash once it is released.
    prepare_site(a,work,windows,bunker,release,verify=not (jp or a.development))
    expected = PORTABLE['sha256']
    if jp:
        import json
        lock = json.loads((HERE.parent/'release.lock.json').read_bytes())
        expected = lock.get('jp', {}).get('portable', {}).get('sha256', 'new')
    if a.development:
        expected = 'new'
    if a.native:
        run(a.node,HERE/'portable_native.mjs',site,a.apk,a.master,target,a.native,a.jobs,expected,
            '--work',work/'native','--check',a.check, *(['--shards', a.shards.resolve()] if a.shards else []))
    else:
        run(a.node,HERE/'portable_web.cjs',site,a.apk,a.master,target,a.edge,a.jobs,expected)
    print(target)


if __name__=='__main__':
    main()
