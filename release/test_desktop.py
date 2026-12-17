"""Tests for release/desktop.py's pin and publish logic (no network, no GitHub)."""
import argparse
import contextlib
import hashlib
import io
import json
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parent))
import desktop  # noqa: E402

SHA = 'a' * 64


class CompilerSelection(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.root = Path(folder.name).resolve()
        self.native = self.root / 'native'
        self.native.mkdir()
        (self.native / 'tools.json').write_text('{}')
        self.file = self.root / 'machine.json'
        self.config = {k: str(self.root) for k in desktop.TOOLS if k != 'edge'}
        self.config['native'] = str(self.native)

    def invoke(self, *options):
        self.file.write_text(json.dumps(self.config))
        args = ['desktop.py', 'build', '1.2.3', '--machine', str(self.file), *options]
        with patch.object(sys, 'argv', args), patch.object(desktop, 'build') as build:
            desktop.main()
        return build.call_args.args

    @unittest.skipUnless(sys.platform == 'win32' and sys.version_info >= (3, 12), 'Windows release command')
    def test_native_build_uses_machine_tools_without_edge(self):
        _, tools, native, checks, resume = self.invoke('--resume', '--check', '4')
        self.assertNotIn('edge', tools)
        self.assertEqual((native, checks, resume), (self.native, 4, True))

    @unittest.skipUnless(sys.platform == 'win32' and sys.version_info >= (3, 12), 'Windows release command')
    def test_browser_requires_explicit_selection(self):
        self.config['edge'] = str(self.root)
        self.assertEqual(self.invoke()[2], self.native)
        self.assertIsNone(self.invoke('--browser')[2])

    def test_native_selection_and_overrides(self):
        parser = argparse.ArgumentParser()
        desktop.add_compiler_options(parser)
        args = parser.parse_args([])
        with patch.dict('os.environ', REINCOMP_NATIVE_TOOLS=str(self.native)):
            self.assertEqual(desktop.compiler(parser, args), self.native)
        with contextlib.chdir(self.root), patch.dict('os.environ', REINCOMP_NATIVE_TOOLS=''):
            default = self.root / 'build-output/native-tools'
            default.mkdir(parents=True)
            (default / 'tools.json').write_text('{}')
            self.assertEqual(desktop.compiler(parser, args), default)
            self.assertEqual(desktop.compiler(parser, args, self.native), self.native)
            args = parser.parse_args(['--native', str(default)])
            self.assertEqual(desktop.compiler(parser, args, self.native), default)

    def test_missing_native_tools_and_incompatible_options_fail(self):
        parser = argparse.ArgumentParser()
        desktop.add_compiler_options(parser)
        parser.add_argument('--resume', action='store_true')
        parser.add_argument('--shards')
        for options in ([], ['--browser', '--native', str(self.native)], ['--browser', '--check', '2'],
                        ['--browser', '--resume'], ['--browser', '--shards', 'cache'], ['--check', '-1']):
            with self.subTest(options=options), contextlib.redirect_stderr(io.StringIO()), self.assertRaises(SystemExit):
                desktop.compiler(parser, parser.parse_args(options), self.root / 'missing')


class Pins(unittest.TestCase):
    def report(self):
        return {'bunker': '1.14.1', 'exe': {'sha256': 'e' * 64, 'size': 9},
                'members': {'game/a.dll': '1', 'game/b.dll': '2', 'game/new.dll': '3', 'pods/x.py': '4'},
                'changed': ['game/b.dll'], 'added': ['game/new.dll'], 'removed': ['game/gone.dll']}

    def test_members_keep_pinned_and_add_changed_and_added(self):
        members = desktop.player_members({'game/a.dll': 'old', 'game/gone.dll': 'old'}, self.report())
        self.assertEqual(members, {'game/a.dll': '1', 'game/b.dll': '2', 'game/new.dll': '3'})

    def test_new_pins_leave_the_inputs_alone(self):
        release = {'portable': {'playerMembers': {'game/a.dll': 'old'}, 'hostObjects': {'x.o': SHA}},
                   'linuxRuntime': {'bunkerVersion': '1.14.0', 'asset': 'old', 'sha256': SHA, 'size': 1}}
        bunker = {'bunker': {'release': 'v1.14.1', 'browserKit': {'file': 'old.zip', 'sha256': SHA}}}
        linux = {'reincompVersion': '0.6.1', 'bunkerVersion': '1.14.1', 'asset': 't.tar.gz', 'sha256': 'b' * 64, 'size': 5}
        kit = {'file': 'k.zip', 'sha256': 'c' * 64}
        new_release, new_bunker = desktop.new_pins(release, bunker, self.report(), 'd' * 64, kit, linux)
        portable = new_release['portable']
        self.assertEqual((portable['bunkerVersion'], portable['sha256'], portable['size'], portable['runtimeManifestSHA256']),
                         ('1.14.1', 'e' * 64, 9, 'd' * 64))
        self.assertEqual(portable['hostObjects'], {})
        self.assertNotIn('reincompVersion', new_release['linuxRuntime'])
        self.assertEqual(new_release['linuxRuntime']['asset'], 't.tar.gz')
        self.assertEqual(new_bunker['bunker']['browserKit'], kit)
        self.assertEqual(release['portable']['hostObjects'], {'x.o': SHA})
        self.assertEqual(bunker['bunker']['browserKit']['file'], 'old.zip')


class Publish(unittest.TestCase):
    def test_asset_state(self):
        self.assertEqual(desktop.asset_state([], 'k.zip', SHA), 'upload')
        self.assertEqual(desktop.asset_state([{'name': 'k.zip', 'digest': 'sha256:' + SHA}], 'k.zip', SHA), 'present')
        with self.assertRaises(SystemExit):
            desktop.asset_state([{'name': 'k.zip', 'digest': 'sha256:' + 'f' * 64}], 'k.zip', SHA)

    def test_repository(self):
        self.assertEqual(desktop.repository('https://github.com/o/bunker.git'), 'o/bunker')
        self.assertEqual(desktop.repository('git@github.com:o/re.comp'), 'o/re.comp')
        with self.assertRaises(SystemExit):
            desktop.repository('https://example.com/o/r')

    def test_changelog_heading(self):
        text = '# Changelog\n\n## 0.6.10 (2026-12-04)\n\n## 0.6.1 (2026-12-03)\n'
        self.assertEqual(desktop.release_notes(text, '0.6.1'), '## 0.6.1 (2026-12-03)')
        self.assertEqual(desktop.release_notes('## 0.6.10 (x)\n', '0.6.1'), '')

    def test_github_notes_reflow_only_prose(self):
        source = ('## 1.1.0 (2026-12-16)\n\n### Bunker\n\n- **Controls.** Move\n  with the D-pad.\n'
                  '  - A nested\n    item.\n- See the [Linux guide](https://example.org/)\n  for GPU requirements.\n\n'
                  'Use files from\none edition.  \nKeep each install separate.\n\n'
                  '```sh\none\n## example\ntwo\n```\n\n## 1.0.5 (2026-12-15)\nOld entry.\n')
        expected = ('## 1.1.0 (2026-12-16)\n\n### Bunker\n\n- **Controls.** Move with the D-pad.\n'
                    '  - A nested item.\n- See the [Linux guide](https://example.org/) for GPU requirements.\n\n'
                    'Use files from one edition.  \nKeep each install separate.\n\n```sh\none\n## example\ntwo\n```')
        self.assertEqual(desktop.release_notes(source, '1.1.0'), expected)
        self.assertEqual(desktop.release_notes(expected, '1.1.0'), expected)

    def test_notes_keep_ordered_lists_and_code(self):
        notes = '## 1.0.0\n\n1. Open\n2. Save\n\n    first\n    second\n\n| A | B |\n|---|---|\n| 1 | 2 |'
        self.assertEqual(desktop.release_notes(notes, '1.0.0'), notes)
        self.assertEqual(desktop.release_notes('## 1.0.0\n\n- Until\n  2099. See the guide.', '1.0.0'),
                         '## 1.0.0\n\n- Until 2099. See the guide.')

    def test_web_pins(self):
        release = {'version': '0.6.1', 'bunker': '1.14.1', 'runtimeManifestSHA256': 'd' * 64,
                   'kit': {'file': 'k.zip', 'sha256': 'c' * 64},
                   'linux': {'reincompVersion': '0.6.1', 'bunkerVersion': '1.14.1', 'asset': 't', 'sha256': SHA, 'size': 5}}
        windows, linux = desktop.web_pins(release, 'r' * 40)
        self.assertEqual(windows, {'bunkerVersion': '1.14.1', 'kitAsset': 'k.zip', 'runtimeRevision': 'r' * 40,
                                   'runtimeManifestSHA256': 'd' * 64, 'kitArchiveSHA256': 'c' * 64})
        self.assertEqual(list(linux), ['reincompVersion', 'bunkerVersion', 'asset', 'sha256', 'size'])

    def test_check_files_finds_a_damaged_part(self):
        with tempfile.TemporaryDirectory() as folder:
            files = Path(folder)
            (files/'runtime').mkdir()
            part = b'runtime bytes'
            (files/'runtime/runtime.part001').write_bytes(part)
            manifest = json.dumps({'sourceExeSHA256': 'e' * 64, 'parts': [
                {'size': len(part), 'sha256': hashlib.sha256(part).hexdigest()}]}).encode()
            (files/'runtime/runtime.json').write_bytes(manifest)
            (files/'k.zip').write_bytes(b'kit')
            (files/'t.tar.gz').write_bytes(b'tar')
            release = {'runtimeManifestSHA256': hashlib.sha256(manifest).hexdigest(), 'exe': {'sha256': 'e' * 64},
                       'kit': {'file': 'k.zip', 'sha256': hashlib.sha256(b'kit').hexdigest()},
                       'linux': {'asset': 't.tar.gz', 'sha256': hashlib.sha256(b'tar').hexdigest()}}
            desktop.check_files(files, release)
            (files/'runtime/runtime.part001').write_bytes(b'runtime bytez')
            with self.assertRaises(SystemExit):
                desktop.check_files(files, release)


class Resume(unittest.TestCase):
    def test_a_stopped_native_build_is_set_aside_and_its_shards_join_the_shared_cache(self):
        with tempfile.TemporaryDirectory() as tmp:
            out = Path(tmp, '0.6.3')
            shards = out/'work/native/shards/gen'
            shards.mkdir(parents=True)
            (shards/'unity-00000.o').write_bytes(b'o')
            (shards/'unity-00000.targets').write_text('defined 1\n')
            stopped = desktop.set_aside(out)
            self.assertFalse(out.exists())
            self.assertTrue(stopped.name.startswith('0.6.3.stopped-'))
            out.mkdir()
            shared = Path(tmp, 'native-shards')
            self.assertEqual(desktop.adopt_shards(stopped, shared), ['gen'])
            self.assertEqual((shared/'gen/unity-00000.targets').read_text(), 'defined 1\n')
            self.assertFalse((stopped/'work/native/shards/gen').exists())

    def test_shards_the_shared_cache_already_has_are_left_alone(self):
        with tempfile.TemporaryDirectory() as tmp:
            stopped = Path(tmp, '0.6.3.stopped-1')
            (stopped/'work/native/shards/gen').mkdir(parents=True)
            (stopped/'work/native/shards/gen/unity-00000.targets').write_text('stopped\n')
            shared = Path(tmp, 'native-shards')
            (shared/'gen').mkdir(parents=True)
            (shared/'gen/unity-00000.targets').write_text('shared\n')
            self.assertEqual(desktop.adopt_shards(stopped, shared), [])
            self.assertEqual((shared/'gen/unity-00000.targets').read_text(), 'shared\n')

    def test_nothing_to_carry_from_a_build_stopped_before_the_exe(self):
        with tempfile.TemporaryDirectory() as tmp:
            stopped = Path(tmp, '0.6.3.stopped-1')
            (stopped/'work').mkdir(parents=True)
            self.assertEqual(desktop.adopt_shards(stopped, Path(tmp, 'native-shards')), [])
            self.assertFalse(Path(tmp, 'native-shards').exists())

    def test_the_shard_cache_is_beside_the_releases_unless_the_machine_names_one(self):
        with tempfile.TemporaryDirectory() as tmp:
            config = Path(tmp, 'machine.json')
            config.write_text(json.dumps({'work': str(Path(tmp, 'releases'))}))
            self.assertEqual(desktop.machine(config, ())['shards'], Path(tmp, 'releases/native-shards').resolve())
            config.write_text(json.dumps({'work': str(Path(tmp, 'releases')), 'shards': str(Path(tmp, 'cache'))}))
            self.assertEqual(desktop.machine(config, ())['shards'], Path(tmp, 'cache').resolve())

    def test_only_a_native_build_resumes(self):
        with tempfile.TemporaryDirectory() as tmp:
            Path(tmp, '0.6.3').mkdir()
            original = desktop.check
            desktop.check = lambda version: {}
            try:
                with self.assertRaises(SystemExit):
                    desktop.build('0.6.3', {'work': Path(tmp)}, native=None, resume=True)
            finally:
                desktop.check = original
            self.assertTrue(Path(tmp, '0.6.3').exists())


if __name__ == '__main__':
    unittest.main()
