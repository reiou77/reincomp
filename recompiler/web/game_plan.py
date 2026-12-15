"""Export the native build's trace lists and patch edits for the web compiler."""
import argparse
from hashlib import sha256
import json
from pathlib import Path
import shutil
import sys
import tempfile
from zipfile import ZipFile

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'build'))
import from_apk
import game_regions
import native_release
sys.path.insert(0,str(ROOT/'build/native_player'))
from generate_abi import ArmImage
from spring_methods import spring_entries


def edits(source, patched):
    if len(source) != len(patched):
        raise ValueError('A fixed-size patch unexpectedly changed the file length')
    result = []
    for base in range(0, len(source), 65536):
        before, after = source[base:base + 65536], patched[base:base + 65536]
        if before == after:
            continue
        i = 0
        while i < len(before):
            if before[i] == after[i]:
                i += 1
                continue
            first = i
            while i < len(before) and before[i] != after[i]:
                i += 1
            result.append({'offset': base + first, 'bytes': after[first:i].hex()})
    return {'sourceSHA256': sha256(source).hexdigest(), 'patchedSHA256': sha256(patched).hexdigest(), 'edits': result}


def prepare(apk, bunker, cxx, out):
    region = game_regions.check_pair(apk)
    game = game_regions.directory(region)
    original = game_regions.PROFILES[region]
    release = json.loads((ROOT / 'bunker.lock.json').read_text())['bunker']['release']
    if 'v' + (bunker / 'VERSION').read_text().strip() != release:
        raise ValueError(f'Expected Bunker {release}')
    patch = native_release.module('bunker_game_patch', bunker / 'android/tools/game_patch.py')
    out.mkdir(parents=True, exist_ok=True)
    with ZipFile(apk) as archive, tempfile.TemporaryDirectory() as work:
        metadata_path = 'assets/bin/Data/Managed/Metadata/global-metadata.dat'
        metadata = archive.read(metadata_path)
        il2cpp = archive.read('lib/arm64-v8a/libil2cpp.so')
        (out/'spring_group.entries').write_bytes(spring_entries(ArmImage(il2cpp),metadata,game/'heads-il2cpp.txt'))
        profile = patch.identify(il2cpp, metadata, region)
        info = {'format': 1, 'apkSHA256': original['apkSHA256'], 'libraries': [],
                'metadata': {'path': metadata_path, **edits(metadata, patch.patch_metadata(metadata, profile, 30000))}}
        # Preserve the original Global plan byte-for-byte for existing shard caches.
        if region != 'global':
            info.update(region=region, masterSHA256=original['masterSHA256'], masterName=original['masterName'])
        for key, name, bias, heads in from_apk.LIBRARIES:
            path = 'lib/arm64-v8a/' + name
            source = il2cpp if key == 'il2cpp' else archive.read(path)
            patched = native_release.patch_runtime_library(
                patch.patch_library(source, profile, 30000), bunker, Path(work), cxx, region) if key == 'il2cpp' else source
            shutil.copyfile(game / Path(heads).name, out / Path(heads).name)
            info['libraries'].append({'name': key, 'path': path, 'bias': int(bias, 0),
                                      'heads': Path(heads).name, **edits(source, patched)})
    info['patches'] = json.loads((game / 'patches.json').read_text())
    for edit in info['patches']:
        if 'original' in edit:
            pos = int(edit['address'], 16) - 0x80000000
            expected = bytes.fromhex(edit['original'])
            if il2cpp[pos:pos+len(expected)] != expected:
                raise ValueError(f"Unexpected {region} instruction at {edit['address']}")
    (out / 'game-plan.json').write_text(json.dumps(info, separators=(',', ':')), encoding='utf-8')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for flag in ('apk', 'bunker', 'cxx', 'out'):
        parser.add_argument('--' + flag, type=Path, required=True)
    args = parser.parse_args()
    prepare(args.apk, args.bunker.resolve(), args.cxx.resolve(), args.out)
