"""Region isolation, native entry tables and JP publisher checks. No private inputs required."""
import hashlib
import io
import json
import os
from pathlib import Path
import re
import sys
import tempfile
import unittest
from unittest.mock import patch
from zipfile import ZipFile

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT / "release"), str(ROOT / "build"), str(ROOT / "build/linux_player")]
import desktop
import desktop_release as kits
import from_apk
import game_regions as regions
import jp_pages
from stage import check_assembly


class Originals(unittest.TestCase):
    def test_folder_installer_checks_player_before_executing_anything(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            for name in ("game.apk", "master", "assets.zip", "player.exe"):
                (root / name).write_bytes(b"unverified")
            args = ["from_apk.py", "--out", str(root), "--apk", str(root / "game.apk"),
                    "--master", str(root / "master"), "--assets", str(root / "assets.zip"),
                    "--jp-player", str(root / "player.exe"), "--no-download"]
            with (patch.object(sys, "argv", args), patch.object(sys, "stderr", new_callable=io.StringIO) as err,
                  patch.object(regions, "check_pair", return_value="jp"), patch.object(from_apk, "step") as step,
                  patch.object(kits, "desktop_release", return_value={"portable": {"sha256": "0" * 64}})):
                with self.assertRaises(SystemExit):
                    from_apk.main()
                self.assertIn("differs from the release pin", err.getvalue())
                step.assert_not_called()
                self.assertFalse((root / "reincomp-jp").exists())

    def test_folder_installer_leaves_existing_player_alone(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            folder = root / "reincomp-jp"
            folder.mkdir()
            marker = folder / "reincomp.exe"
            marker.write_bytes(b"existing")
            args = ["from_apk.py", "--out", tmp, "--apk", tmp, "--master", tmp, "--assets", tmp]
            with (patch.object(sys, "argv", args), patch.object(sys, "stderr", new_callable=io.StringIO) as err,
                  patch.object(regions, "check_pair", return_value="jp"), patch.object(from_apk, "step") as step):
                with self.assertRaises(SystemExit):
                    from_apk.main()
                self.assertIn("already exists", err.getvalue())
                step.assert_not_called()
            self.assertEqual(marker.read_bytes(), b"existing")

    def test_renamed_inputs_match_by_digest_and_cannot_cross(self):
        for name, game in regions.PROFILES.items():
            other = regions.PROFILES["global" if name == "jp" else "jp"]
            files = {"game": game["apkSHA256"], "data": game["masterSHA256"], "other": other["masterSHA256"]}
            with patch.object(regions, "digest", files.__getitem__):
                self.assertEqual(regions.check_pair("game", "data"), name)
                with self.assertRaisesRegex(ValueError, re.escape(game["masterName"])):
                    regions.check_pair("game", "other")
        with self.assertRaises(ValueError):
            regions.identify("a" * 64)

    def test_launcher_and_compiler_agree(self):
        keys = set()
        for region, game in regions.PROFILES.items():
            source = (ROOT / "launcher" / f"region_{region}.go").read_text()
            values = dict(re.findall(r'^\s*(\w+)\s+= "([^"]+)"', source, re.M))
            self.assertEqual(values["gameRegion"], region)
            for key, prop in (("gameAPK", "apkSHA256"), ("originalMasterHash", "masterSHA256"),
                              ("inputMasterName", "masterName")):
                self.assertEqual(values[key], game[prop])
            for key in ("playerDirectory", "updatePrefix", "linuxState", "linuxPrefix", "windowsKit"):
                self.assertNotIn(values[key], keys)
                keys.add(values[key])

    def test_kit_checks_the_apk_libraries_metadata_and_data_independently(self):
        jp = regions.PROFILES["jp"]
        plan = {"region": "jp", "apkSHA256": jp["apkSHA256"], "masterName": jp["masterName"],
                "masterSHA256": jp["masterSHA256"], "metadata": {"sourceSHA256": jp["metadataSHA256"]},
                "libraries": [{"name": lib, "sourceSHA256": jp[lib+"SHA256"]} for lib in ("unity", "il2cpp")]}

        def check(override):
            with ZipFile(io.BytesIO(), "w") as kit:
                kit.writestr("kit.json", json.dumps({"region": "jp", "reincompVersion": kits.VERSION,
                                                     "bunkerVersion": kits.PORTABLE["bunkerVersion"]}))
                kit.writestr("game-plan.json", json.dumps({**plan, **override}))
                kit.writestr("link/runtime-link.json", '{"region":"jp"}')
                return kits.check_region(kit, "jp")

        self.assertEqual(check({})[1], plan)
        for key in plan:
            value = {"metadata": {"sourceSHA256": ""}, "libraries": plan["libraries"][:1]}.get(key, "global")
            with self.subTest(key=key), self.assertRaises(ValueError):
                check({key: value})

    def test_linux_guest_marker(self):
        with tempfile.TemporaryDirectory() as tmp:
            lib = Path(tmp) / "GameAssembly.so"
            for region, content in (("global", b"old"), ("jp", b"reincomp-guest:nierspjp:3.7.1\0")):
                lib.write_bytes(content)
                check_assembly(lib, region)
                with self.assertRaises(ValueError):
                    check_assembly(lib, "jp" if region == "global" else "global")

    @unittest.skipUnless(os.environ.get("REINCOMP_JP_APK") and os.environ.get("REINCOMP_JP_MASTER"),
                         "optional real JP files")
    def test_original_jp_pair(self):
        apk = Path(os.environ["REINCOMP_JP_APK"])
        self.assertEqual(regions.check_pair(apk, os.environ["REINCOMP_JP_MASTER"]), "jp")
        with ZipFile(apk) as z:
            for name, path in (("il2cpp", "lib/arm64-v8a/libil2cpp.so"), ("unity", "lib/arm64-v8a/libunity.so"),
                               ("metadata", "assets/bin/Data/Managed/Metadata/global-metadata.dat")):
                self.assertEqual(hashlib.sha256(z.read(path)).hexdigest(), regions.PROFILES["jp"][name + "SHA256"])


class Guest(unittest.TestCase):
    def test_every_translated_entry_has_a_corresponding_head(self):
        mapping = regions.guest_addresses("jp")
        self.assertEqual(len(set(mapping.values())), len(mapping))
        jp = regions.directory("jp")
        all_heads = set()
        for lib, count in (("il2cpp", 531278), ("unity", 71184)):
            filename = f"heads-{lib}.txt"
            entries = (jp / filename).read_text().split()
            self.assertEqual(len(entries), count)
            jp_heads = set(entries)
            self.assertEqual(entries, sorted(jp_heads))
            all_heads.update(pc[2:] for pc in entries)
            global_heads = set((regions.GAME / filename).read_text().split())
            for key, pc in mapping.items():
                if "0x" + key in global_heads:
                    self.assertIn("0x" + pc, jp_heads, key)
        for folder in ("host", "build/linux_player", "build/native_player"):
            for path in (ROOT / folder).iterdir():
                if path.suffix not in {".cpp", ".h", ".c"}:
                    continue
                for kind, key in re.findall(r"\bGAME_(PC64|PC|WRAP|SUB|REAL|LIVENESS)\(([0-9a-f]{8})\)",
                                            path.read_text(encoding="utf-8")):
                    self.assertIn(key, mapping, path)
                    if kind not in ("PC", "PC64"):
                        self.assertIn(mapping[key], all_heads, path)
        springs = (jp / "spring_group.entries").read_text().split()
        self.assertEqual(len(springs), 79)
        self.assertTrue({f"{int(s,16):08x}" for s in springs} <= all_heads)

    def test_link_arguments_switch_whole_spring_group(self):
        args = ["--shared", "--wrap=sub_825b0544"]
        for i in range(79):
            key = f"{i:08x}"
            args.extend([f"--wrap=sub_{key}", f"--defsym=__wrap_sub_{key}=sub_{key}_spring"])
        self.assertEqual(regions.regional_link_args(args, "global"), args)
        new = regions.regional_link_args(args, "jp")
        self.assertEqual(len(args), len(new))
        self.assertEqual(new[1], "--wrap=sub_" + regions.guest_addresses("jp")["825b0544"])
        self.assertFalse(set(args[2:]) & set(new))
        with self.assertRaises(ValueError):
            regions.regional_link_args(args[:-1], "jp")


class Publishing(unittest.TestCase):
    def test_jp_offline_archive_rejects_user_files_and_unpinned_parts(self):
        base = "builder/"
        jp = {"portable": {"runtimeManifestSHA256": "runtime"}, "workers": {"linux-play.sh": "worker"},
              "linuxRuntime": {"asset": "linux.tar.gz", "sha256": "linux"}}
        notices = json.dumps({"parts": ["notices.zip"], "size": 0}).encode()
        files = {"site/windows-jp/kit.json": "kit", "site/windows-jp/game-plan.json": "plan",
                 "site/windows-jp/runtime/runtime.json": "runtime",
                 "site/windows-jp/runtime/runtime.part001": "part",
                 "site/bundles/notices.json": hashlib.sha256(notices).hexdigest(),
                 "site/bundles/notices.zip": jp_pages.NOTICES[1], "site/linux-play.sh": "worker",
                 "linux/linux.tar.gz": "linux"}
        data = {"site/windows-jp/kit.json": {"files": {"game-plan.json": "plan"}},
                "site/windows-jp/runtime/runtime.json": {"kitSHA256": "kit", "parts": [{"sha256": "part"}]}}
        with ZipFile(io.BytesIO(), "w") as z:
            for name in (*files, "builder.json", "README.txt", "reincomp-builder", "reincomp-builder.exe"):
                z.writestr(base + name, json.dumps(data[name]) if name in data else b"")
            jp_pages.check_contents(z, base, files, jp)
            with self.assertRaisesRegex(ValueError, "release pins"):
                jp_pages.check_contents(z, base, {**files, "site/windows-jp/runtime/runtime.part001": "bad"}, jp)
            z.writestr(base + "game.apk", b"private")
            with self.assertRaisesRegex(ValueError, "Unexpected"):
                jp_pages.check_contents(z, base, files, jp)
            with self.assertRaisesRegex(ValueError, "release pins"):
                jp_pages.check_contents(z, base, {**files, "game.apk": "private"}, jp)

    def test_global_pack_cannot_reuse_old_jp_pins(self):
        old = {"portable": {"playerMembers": {}}, "jp": {"offline": "previous"}}
        lock, _ = desktop.new_pins(old, {"bunker": {}}, {"bunker": "2.0.5", "exe": {"sha256": "e", "size": 5},
            "members": {}}, "x", {}, {"bunkerVersion": "2.0.5", "asset": "global", "sha256": "b", "size": 4})
        self.assertNotIn("jp", lock)
        self.assertIn("jp", old)

    def test_bunker_pin_is_only_present_with_a_verified_jp_release(self):
        linux = {"reincompVersion": "1.2.0", "bunkerVersion": "2.1.0", "size": 8, "sha256": "d" * 64,
                 "asset": "reincomp-linux-x86_64-1.2.0.tar.gz"}
        release = {"version": "1.2.0", "bunker": "2.1.0", "runtimeManifestSHA256": "a" * 64,
                   "kit": {"file": "global.zip", "sha256": "b" * 64}, "linux": linux}
        global_win, global_linux = desktop.web_pins(release, "rev")
        self.assertNotIn("jp", global_win)
        jp = {"portable": {"runtimeManifestSHA256": "f" * 64},
              "linuxRuntime": {**linux, "asset": "reincomp-linux-jp-x86_64-1.2.0.tar.gz"}}
        win, lin = desktop.web_pins({**release, "jp": jp}, "rev")
        self.assertEqual(win.pop("jp"), jp_pages.feed(jp))
        self.assertEqual((win, lin), (global_win, global_linux))


if __name__ == "__main__":
    unittest.main()
