"""Build DlssBridge.dll, the MSVC-compiled link to NVIDIA DLSS.

NVIDIA's Windows NGX library targets MSVC, so it cannot join the MinGW-built
Fsr31.dll. This script fetches the pinned NGX headers and static library from
NVIDIA's DLSS SDK, checks them against release.lock.json and compiles
build/native_player/dlss-bridge.cpp with cl.exe. Run it from a Visual Studio
developer prompt (x64). The SDK files are downloaded, never committed: NVIDIA's
licence allows them only inside a built application.

    python build/dlss_bridge.py --out <folder>
"""
import argparse
import hashlib
import json
import shutil
import subprocess
import sys
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
NATIVE = ROOT / 'build/native_player'


def sha256(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def fetch(pin, sdk):
    """Download each pinned NGX file once and return the SDK folder."""
    base = f"https://raw.githubusercontent.com/{pin['repository']}/{pin['commit']}/"
    for name, digest in pin['files'].items():
        target = sdk / name
        if target.is_file() and sha256(target) == digest:
            continue
        target.parent.mkdir(parents=True, exist_ok=True)
        part = target.with_suffix(target.suffix + '.part')
        with urllib.request.urlopen(base + name) as response, part.open('wb') as out:
            shutil.copyfileobj(response, out)
        if sha256(part) != digest:
            part.unlink()
            sys.exit(f'{name}: the download is not the file pinned in release.lock.json')
        part.replace(target)
    return sdk


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--out', type=Path, required=True, help='folder for DlssBridge.dll')
    ap.add_argument('--work', type=Path, help='download and build folder (default: <out>/dlss-work)')
    a = ap.parse_args()
    if not shutil.which('cl'):
        ap.error('Run this from a Visual Studio x64 developer prompt (cl.exe is not on PATH)')
    pin = json.loads((ROOT / 'release.lock.json').read_text())['dlss_sdk']
    out = a.out.resolve()
    work = (a.work or out / 'dlss-work').resolve()
    out.mkdir(parents=True, exist_ok=True)
    sdk = fetch(pin, work / 'sdk')
    subprocess.run(['cl', '/nologo', '/O2', '/MT', '/EHsc', '/std:c++17', '/W3', '/LD',
                    '/I', sdk / 'include', '/I', ROOT / 'third_party/vulkan-headers/include', '/I', NATIVE,
                    NATIVE / 'dlss-bridge.cpp', '/Fo' + str(work) + '\\', '/Fe' + str(out / 'DlssBridge.dll'),
                    '/link', '/INCREMENTAL:NO', '/Brepro', sdk / 'lib/Windows_x86_64/x64/nvsdk_ngx_s.lib',
                    'version.lib', 'advapi32.lib', 'user32.lib'], check=True, cwd=work)
    for leftover in ('DlssBridge.lib', 'DlssBridge.exp'):
        (out / leftover).unlink(missing_ok=True)
    print(out / 'DlssBridge.dll')


if __name__ == '__main__':
    main()
