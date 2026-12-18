"""Add local External Mods to a prepared Bunker mobile build tree."""
import argparse
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

from native_release import (NATIVE, ROOT, add_mod_pages, calendar_overlay, external_gameplay_overlay, overview_overlay,
                            prepare_calendar_bonuses, prepare_challenge_tests, prepare_content, prepare_input_bindings,
                            prepare_mod_library, stage_reported_fixes)
from native_player.mod_player import add_player_support


def add_fields(app, cpp, server):
    """Install only the generic renderer, binary interface and interpreter."""
    sources = {ROOT/"host/fields": cpp/"host/fields", ROOT/"sdk/field": cpp/"sdk/field"}
    for source, dest in sources.items():
        dest.mkdir(parents=True, exist_ok=True)
        for header in source.glob("*.h"):
            if header.name not in ("desktop.h", "program.h"):
                shutil.copy2(header, dest/header.name)
    shutil.copy2(ROOT/"sdk/reincomp_scene.h", cpp/"sdk")
    for name in ("real_time_unity.h", "mod_session.h"):
        (cpp/"host"/name).write_text(f'#include "../{name}"\n', encoding="ascii")
    crate = server.parent/"field_vm"
    (crate/"src").mkdir(parents=True, exist_ok=True)
    for name in ("Cargo.toml", "Cargo.lock", "src/lib.rs"):
        shutil.copy2(ROOT/"host/field_vm"/name, crate/name)
    # When updating a prepared build, the obsolete generated registry and
    # adapter must not wind up in the distribution or packaged Python tree.
    (cpp/"registered-scene.h").unlink(missing_ok=True)
    (app/"external_mods/player-stages.json").unlink(missing_ok=True)
    shutil.copy2(NATIVE / "octo_cache.py", app)
    # Let the existing revision and held-list handling serve our map, while
    # keeping the player's private scene slots out of the texture pack UI.
    replace(server / "internal/translation/textures.go",
            ('\tt, err := texturesOf(root, platform, listPath, enabled)',
             '\tscenes := filepath.Join(filepath.Dir(root), "external-mod-scenes", platform)\n'
             '\tenabled = append(enabled, ReadEnabled(scenes)...)\n'
             '\tt, err := texturesOf(root, platform, listPath, enabled)'),
            ('\t\tp, err := LoadTexturePack(filepath.Join(root, id+"."+platform))',
             '\t\tp, err := LoadTexturePack(filepath.Join(root, id+"."+platform))\n'
             '\t\tif err != nil && len(id) == 38 && id[:6] == "scene-" {\n'
             '\t\t\tp, err = LoadTexturePack(filepath.Join(filepath.Dir(root), "external-mod-scenes", platform, id+"."+platform))\n'
             '\t\t}'))


def replace(path, *pairs):
    source = path.read_text(encoding="utf-8")
    for before, after in pairs:
        if source.count(after) == 1:
            continue
        if isinstance(before, tuple):  # First match covers previously integrated source trees.
            before = next((candidate for candidate in before if candidate in source), before[-1])
        if source.count(before) != 1:
            raise ValueError(f"Bunker integration changed in {path.name} at {before!r}")
        source = source.replace(before, after)
    path.write_text(source, encoding="utf-8", newline="\n")


def prepare(bunker):
    release = json.loads((ROOT / "bunker.lock.json").read_bytes())["bunker"]["release"]
    if (bunker / "VERSION").read_text().strip() != release.removeprefix("v"):
        raise ValueError(f"Use a prepared Bunker {release} build tree")
    main = bunker / "android/app/src/main"
    app, cpp = main / "python", main / "cpp"
    if not (app / "web/templates/base.html").is_file():
        raise ValueError("Run Bunker's scripts/prepare.py before adding External Mods")

    # Let Bunker regenerate the service from its overlay. Editing the generated
    # file directly would break prepare.py's digest check on the next build.
    with tempfile.TemporaryDirectory() as scratch:
        updates = {}
        calendar_overlay(bunker / "overlays/server", Path(scratch), updates)
        for target, source in updates.items():
            shutil.copyfile(source, target)
    # The 1.2 report fixes go in the same overlays, plus their hook patch.
    staged = stage_reported_fixes(bunker)
    companion_patch = bunker / "patches/zz-variation-companions.patch"
    if not companion_patch.exists():
        shutil.copyfile(NATIVE / "variation-companions.patch", companion_patch)
        staged = True
    service = bunker / "server/internal/service/bunker_notices.go"
    if updates or staged or not (bunker / "server/internal/masterdata/bunker_variation_events.go").is_file() or (
            "func correctEventRewards(" not in service.read_text(encoding="utf-8")):
        subprocess.run([sys.executable, "-X", "utf8", "scripts/prepare.py"], cwd=bunker, check=True)

    # Integrated trees already have the other player changes.
    if (bunker / "overlays/server/mobile/multiplayer.go").is_file() and (cpp / "external-program.h").is_file():
        prepare_calendar_bonuses(app)
        return

    # iOS packages the same Python tree, then overlays ios/python. Install
    # only from the local start functions, never from a served create_app.
    prepare_input_bindings(app, mobile=bunker)
    prepare_content(app)
    prepare_mod_library(app, mobile=bunker)
    prepare_challenge_tests(bunker / "android/tools")
    with tempfile.TemporaryDirectory() as scratch:
        overlay = external_gameplay_overlay(bunker / "server", Path(scratch))
        overlay.update(overview_overlay(bunker / "server", Path(scratch)))
        for target, source in overlay.items():
            shutil.copyfile(source, target)
    # Both launchers set the backup folder to <tools>/backups before Start.
    # Register before the first catalogue load even if the editor never opens.
    replace(bunker / "server/mobile/server.go",
            ('"lunar-tear/server/migrations"', '"lunar-tear/server/migrations"\n\t"lunar-tear/server/mobile/overview"'),
            ('masterdata.SetContentDir(dataRoot)', '''if backups := currentBackupDir(); backups != "" && calendar == nil {
		if err := overview.RegisterBuilder(dataRoot, assetRoot, filepath.Dir(backups), bunkerversion.Version); err != nil && !os.IsExist(err) {
			log.Printf("registering builder preset: %v", err)
		}
	}
	masterdata.SetContentDir(dataRoot)'''))
    # Android's update path can run before ToolsRuntime.start has copied the
    # original master. Use the same installation step for both entry points.
    replace(main / "java/org/veritr1x/bunker/ToolsRuntime.java",
            ('static void start(Context context,Reporter reporter) throws Exception {',
             'static void ensureOriginal(Context context) throws IOException {'),
            ('        if(!Python.isStarted())Python.start(new AndroidPlatform(context));\n        String result=',
             '''    }
    static void start(Context context,Reporter reporter) throws Exception {
        ensureOriginal(context);
        File directory=directory(context);
        if(!Python.isStarted())Python.start(new AndroidPlatform(context));
        String result='''),
            ('static void updateData(Context context) {', 'static void updateData(Context context) throws IOException {'),
            ('if(!DataUpdate.needed(data,directory(context),BuildConfig.BUNKER_VERSION))return;',
             'if(!DataUpdate.needed(data,directory(context),BuildConfig.BUNKER_VERSION))return;\n        ensureOriginal(context);'))
    replace(main / "java/org/veritr1x/bunker/FilesStore.java",
            ('for(String name:new String[]{"game.db","auth.db","auth.key"})',
             'for(String name:new String[]{"game.db","auth.db","auth.key","external-checkpoints.json"})'))
    replace(bunker / "ios/launcher/LunarLauncher.m",
            ('for (NSString *file in @[@"game.db", @"auth.db", @"auth.key"])',
             'for (NSString *file in @[@"game.db", @"auth.db", @"auth.key", @"external-checkpoints.json"])'))
    add_mod_pages(app)
    add_player_support(cpp)
    add_fields(app, cpp, bunker / "server")
    for platform, path, create in (
        ("android", app / "android_runtime.py", "app = create_app(_token, _base_url)"),
        ("ios", bunker / "ios/python/ios_runtime.py", "app = android_runtime.create_app(token, url)"),
    ):
        replace(path, (create, create + "\n    from external_mods import pages\n"
                       f'    pages.install(app, Path(tools_root), "{platform}")'))
    # Chaquopy must extract manager.html for Jinja's FileSystemLoader.
    replace(bunker / "android/app/build.gradle", (
        "extractPackages 'web',", "extractPackages 'external_mods', 'web',"))

    replace(cpp / "mobile_bindings.h",
            ("    if (scope==CB_CAMERA) {\n", """    if (scope==CB_CAMERA) {
#if defined(BUNKER_REAL_TIME) && (defined(__ANDROID__) || defined(__APPLE__))
        extern void rein_game_buttons(unsigned) __attribute__((weak));
        if (rein_game_buttons) rein_game_buttons(0);
#endif
"""),
            ("    m->key_buttons=out & ~pad;", """#if defined(BUNKER_REAL_TIME) && (defined(__ANDROID__) || defined(__APPLE__))
    extern void rein_game_buttons(unsigned) __attribute__((weak));
    if (rein_game_buttons) {
        unsigned game=out;
        if(mb_key(m,'q'))game|=MB_BIT(PAD_BTN_LB);
        if(mb_key(m,'f'))game|=MB_BIT(PAD_BTN_RB);
        if(mb_key(m,'e'))game|=MB_BIT(PAD_BTN_A);
        rein_game_buttons(scope==CB_FIELD ? game : 0);
    }
#endif
    m->key_buttons=out & ~pad;"""))

    # Both ARM64 players call real_time_frame on Unity's EventSystem thread.
    # Keep the portable reader and renderer in the app, with no code loader.
    for path in [*sorted((ROOT / "host").glob("mod_*.h")), NATIVE / "mobile-stories.h"]:
        shutil.copy2(path, cpp / path.name)
    replace(cpp / "real_time_battle.h",
            ('#include <cstdint>', '#include <cstdint>\n#include "mod_quickbar.h"'),
            ("bool cycle = false, pad = false;", "bool cycle = false, pad = false;\n    unsigned techniques = 0;"),
            ("bool cleared = false;", "bool cleared = false;\n    QuickBar bar{};"))
    replace(cpp / "real_time_controls.h",
            ("pending.cycle |= (down & Target)!=0;",
             "pending.cycle |= (down & Target)!=0;\n        pending.techniques |= down & QuickBar::mask;"))
    replace(cpp / "real_time_view.h",
            ('#include "real_time_touch.h"', '#include "real_time_touch.h"\n#include "mod_quick_view.h"'),
            ("    struct Layout {", "    struct Layout {\n        QuickView<Piece> quick;"),
            ("        if (!touch && d.pad!=v.pad) {",
             "        v.quick.render(*this,d.bar,touch);\n        if (!touch && d.pad!=v.pad) {"))
    replace(cpp / "real_time_handheld.h",
            ("        contacts.contact(layout,id,p.x,p.y,state);",
             """        if (state==0 && id>=0) {
            unsigned hit=keys.state.bar.hit(p.x,p.y,int(layout.width*layout.scale+.5f),int(layout.height*layout.scale+.5f));
            if (hit) {
                if (!keys.pending.cancel) keys.pending.techniques|=hit;
                return;
            }
        }
        contacts.contact(layout,id,p.x,p.y,state);"""))
    replace(cpp / "real_time_orders.h",
            ('#include "real_time_battle.h"', '#include "real_time_battle.h"\n#include "mod_tactics.h"'),
            ("Id wanted=r.enemy(before,cycle);", "Id wanted=tactics().target(fight,r,before,cycle);"),
            ("fight.advance(r,focus,elapsed);",
             "tactics().advance(fight,r,focus,elapsed,wave,[&](Id id){ return percent(r.get(id)); });"),
            ("fight.announce(sourceId);", "tactics().announce(fight,*caster);"),
            ("poll(&preview,&keys);", "tactics().techniques.populate(preview,fight.tick);\n"
             "        poll(&preview,&keys);\n        if (r.enemyAlive) tactics().techniques.apply(keys,fight.tick);"),
            ("d.cleared=!r.enemyAlive;", "d.cleared=!r.enemyAlive;\n        tactics().techniques.populate(d,fight.tick);"),
            ("if (selected && selected->active) fight.input(keys);",
             "tactics().suggest(fight,r,keys);\n        if (selected && selected->active) fight.input(keys);"),
            ("fight.started(*caster,false);", "tactics().started(fight,*caster,false);"),
            ("fight.choose(r,count,sourceId);", "tactics().prefer(fight,r,fight.choose(r,count,sourceId));"),
            ("fight.started(*r.find(id));", "tactics().started(fight,*r.find(id));"))
    replace(cpp / "real_time.cpp",
            ('#include "real_time_handheld.h"', '#include "real_time_handheld.h"\n#include "external-player.h"'),
            ('    auto f=std::fopen(settingsPath,"r");',
             '    bool local=false;\n#ifdef REINCOMP_MOBILE_STORIES\n'
             '    local=reincomp::stories::mobileStories().local.load();\n#endif\n'
             '    tactics().load(local?std::filesystem::path(settingsPath).parent_path():std::filesystem::path{});\n'
             '    if (tactics().scoped || tactics().techniques.enabled) return true;\n'
             '    int choice=external_player(local?settingsPath:nullptr).real_time;\n'
             '    if (choice>=0) return choice!=0;\n    auto f=std::fopen(settingsPath,"r");'),
            ('#include "real_time.h"', '#include "real_time.h"\n#ifdef REINCOMP_MOBILE_STORIES\n'
             '#include "mobile-stories.h"\n#endif'),
            ("    if (!attempted) {", "    #ifdef REINCOMP_MOBILE_STORIES\n"
             "    if (report) reincomp::stories::mobileStories().frame(api,report,now());\n"
             "    #endif\n    if (!attempted) {"))
    # The path is app-owned on each platform. Remote play passes no local root.
    replace(main / "java/org/veritr1x/bunker/DisplayPatch.java",
            ("    private static native void battleModsPath(String path);",
             "    private static native void localStoryRoot(String path);\n"
             "    private static native void battleModsPath(String path);"),
            ('            System.loadLibrary("bunkerdisplay");',
             '            System.loadLibrary("bunkerdisplay");\n'
             '            localStoryRoot(RemoteServer.host(context).isEmpty() ? tools.getPath() : "");'))
    replace(bunker / "ios/launcher/LunarLauncher.m",
            ("static NSString *StartServer(void) {",
             "extern void reincomp_story_root(const char *path);\nstatic NSString *StartServer(void) {"),
            ("    error = host ? LTPlayOnServer(", "    reincomp_story_root(host ? NULL : ToolsRoot().fileSystemRepresentation);\n"
             "    error = host ? LTPlayOnServer("))
    replace(bunker / "ios/launcher/LunarLauncher.m",
            ("extern void reincomp_story_root(const char *path);",
             "extern void reincomp_story_save(const char *path);\nextern void reincomp_story_root(const char *path);"),
            ("    reincomp_story_root(host ? NULL", "    reincomp_story_save(gSaves.fileSystemRepresentation);\n"
             "    reincomp_story_root(host ? NULL"))
    # A follow profile takes just the right stick. The left stick continues to
    # drive the game, and the two-stick shortcut still detaches the camera.
    replace(main / "java/org/veritr1x/bunker/PadInput.java",
            ("    private static native boolean freeCamActive();",
             """    private static native boolean freeCamActive();
    private static native boolean profileActive();
    private static native void profileCenter();
    private static native void profileRequest();
    private boolean tracking() {
        try { return profileActive(); } catch (UnsatisfiedLinkError unavailable) { return false; }
    }"""),
            ("        if (camera) {",
             """        if (play && bit(pressed, BTN_R3) && tracking()) {
            profileCenter();
            pressed &= ~(1 << BTN_R3);
        }
        if (camera) {
            if (bit(pressed, BTN_RB)) {
                try { profileRequest(); } catch (UnsatisfiedLinkError unavailable) { /* Older game library. */ }
            }"""),
            (("""        if (game && tracking() && !overGamePage()) {
            freeCamPad(0, 0, rx, -ry, 0, 0, false, dt);
        } else if (rx != 0 || ry != 0) {""", "        if (rx != 0 || ry != 0) {"),
             """        if (game && tracking() && !overGamePage()) {
            freeCamPad(lx, -ly, rx, -ry, 0, 0, false, dt);
        } else if (rx != 0 || ry != 0) {"""))
    replace(bunker / "ios/launcher/LunarPad.m",
            ('    if (game && free_cam_active() && !(pressed & MB_BIT(PAD_BTN_B))) {',
             '    if (game && (pressed & MB_BIT(PAD_BTN_R3)) && external_follow_active()) {\n'
             '        external_follow_recenter(); pressed &= ~MB_BIT(PAD_BTN_R3);\n'
             '    }\n'
             '    if (game && free_cam_active() && !(pressed & MB_BIT(PAD_BTN_B))) {\n'
             '        if (pressed & MB_BIT(PAD_BTN_RB)) external_follow_request();'),
            (('''    if (game && external_follow_active()) {
        const float left[2] = {0,0}, right[2] = {(float)aim.x, (float)-aim.y};
        free_cam_pad(left, right, 0, 0, 0, (float)dt);
        aim = CGPointZero;
    }
    aim.x *= _settings.cursor_speed * dt;''', '    aim.x *= _settings.cursor_speed * dt;'),
             '''    if (game && external_follow_active()) {
        if (!external_follow_pad(p.leftThumbstick.xAxis.value, p.leftThumbstick.yAxis.value,
                                 p.rightThumbstick.xAxis.value, p.rightThumbstick.yAxis.value)) {
            const float left[2] = {0,0}, right[2] = {(float)aim.x, (float)-aim.y};
            free_cam_pad(left, right, 0, 0, 0, (float)dt);
        }
        aim = CGPointZero;
    }
    aim.x *= _settings.cursor_speed * dt;'''))
    # The simulator bridge links LunarPad.m without the Unity camera.
    pad_test = bunker / "ios/devtools/ControlHost/PadInputTest.m"
    if pad_test.is_file():
        stub = "void free_cam_request_toggle(void) { freeCamToggles++; }"
        follow = "void free_cam_request_follow(FreeCamMode mode) { (void)mode; }"
        if follow not in pad_test.read_text(encoding="utf-8"):
            replace(pad_test, (stub, stub + "\n" + follow))
        replace(pad_test, (follow, follow + """
int external_follow_active(void) { return 0; }
void external_follow_request(void) {}
void external_follow_recenter(void) {}"""),
                ("void external_follow_recenter(void) {}",
                 "void external_follow_recenter(void) {}\n"
                 "int external_follow_pad(float lx, float ly, float rx, float ry) { "
                 "(void)lx; (void)ly; (void)rx; (void)ry; return 0; }"))
    # Cross-compile one interpreter for each phone target. Its imports
    # are private to the engine and the guest linker exposes no host APIs.
    flags = (("-DREINCOMP_MOBILE_STORIES -DREINCOMP_PACKAGED_STAGE -fexceptions -fno-rtti",
              "-fno-exceptions -fno-rtti"),
             "-DREINCOMP_MOBILE_STORIES -DREINCOMP_FIELD_VM -fexceptions -fno-rtti")
    build_vm = ('cargo build --locked --release --manifest-path "$root_dir/field_vm/Cargo.toml" '
                '--target "$field_target" --target-dir "$root_dir/.build/field-vm"\n'
                'field_lib="$root_dir/.build/field-vm/$field_target/release/libreincomp_field.a"\n')
    replace(bunker / "ios/tools/build_framework.sh", flags,
            ('framework="$out/LunarTear.framework"',
             'field_target=aarch64-apple-ios\n'
             'if [ "$platform" = iphonesimulator ]; then field_target=aarch64-apple-ios-sim; fi\n'
             + build_vm + 'framework="$out/LunarTear.framework"'),
            ('"$work/real_time.o" -lc++', '"$work/real_time.o" "$field_lib" -lc++'))
    replace(bunker / "android/tools/build_native.sh", flags,
            ('battle_object="$(mktemp', 'field_target=aarch64-linux-android\n' + build_vm + 'battle_object="$(mktemp'),
            (("-llog -lGLESv3 -lEGL -landroid -Wl,--exclude-libs,ALL -lc++_static -lc++abi -lunwind -lm",
              "-llog -lGLESv3 -lEGL -landroid -lm"),
             '"$field_lib" -llog -lGLESv3 -lEGL -landroid -Wl,--exclude-libs,ALL -lc++_static -lc++abi -lunwind -ldl -lm'))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("bunker", type=Path, help="prepared Bunker source directory to update in place")
    prepare(parser.parse_args().bunker.resolve())
