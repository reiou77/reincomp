"""Stage Bunker's native modules without changing the upstream desktop checkout."""
import os
from pathlib import Path
import shutil
import subprocess
import sys

SOURCE = Path(__file__).resolve().parent
SHARED = ('controller_actions.c', 'battle_mods.c', 'free_cam.c')


def add_player_support(folder):
    """Shared by the two desktop targets and the prepared phone source tree."""
    for name in ('external-player.h', 'external-follow.h', 'external-inertia.h', 'external-follow.inc', 'external-program.h'):
        shutil.copy2(SOURCE/name, folder/name)
    for marker, patch in [('#include "external-follow.h"', 'external-player.patch'),
                          ('external_follow_pad(', 'external-stick.patch')]:
        if marker not in (folder/'free_cam.c').read_text(encoding='utf-8'):
            subprocess.run(['git', '-c', 'core.autocrlf=false', 'apply', '--no-index',
                            SOURCE/patch], cwd=folder, check=True,
                           env={**os.environ, 'GIT_CEILING_DIRECTORIES': str(folder.resolve().parent)})
    add_story_skip(folder)
    for name in SHARED:
        if '#include "external-' not in (folder/name).read_text(encoding='utf-8'):
            raise ValueError(f'Incomplete external player support in {name}')


# Y in a story scene, on every player: the core's skip finds no button there, because the scene's SKIP
# (RecollectionMenuAction) fades out a few seconds after the last touch. Ask for the skip dialog as the
# button's own handler does (as desktop-skip.h does on Windows).
STORY_SKIP = """// Y in a story scene: its SKIP (RecollectionMenuAction, top right) fades out a few seconds after the last
// touch, and a tap in its corner first only brings it back. Ask for the skip dialog as the button's own handler
// does, while its HUD layer is in (_masterEnabled, set by In and Out), the game has not hidden skipping
// (KernelGameplay.InvisibleSkipButton) and no dialog is open (the skip question itself, for one).
static int story_skip(void) {
    static const char *const managers[] = {"CommonDialogManager", "DialogManager"};
    for (size_t i = 0; i < 2; ++i) {
        void *k = klass("Dark.View.UserInterface.Dialog", managers[i]), *manager = NULL;
        if (k && invoke(k, NULL, "get_Instance", 0, NULL, &manager) && manager &&
            number(field(manager, "_dialogs"), "_size")) return 0;
    }
    void *kernel = klass("Dark", "KernelGameplay"), *box = NULL;
    uint8_t hidden = 0;
    if (kernel && invoke(kernel, NULL, "get_InvisibleSkipButton", 0, NULL, &box) && unbox(box, &hidden, 1) && hidden) return 0;
    void *k = klass("Dark.View.HeadUpDisplay.Mission", "RecollectionMenuAction");
    void *found = k ? instances("Dark.View.HeadUpDisplay.Mission", "RecollectionMenuAction") : NULL;
    uintptr_t n = found ? api.array_length(found) : 0;
    for (uintptr_t i = 0; i < n; ++i) {
        void *menu = item(found, i);
        if (flag(menu, "_masterEnabled") && invoke(k, menu, "OnTapMenuButton", 0, NULL, NULL)) return 1;
    }
    return 0;
}
"""


def add_story_skip(folder):
    """Bunker's controller core (controller_actions.c), staged for any player."""
    path = folder/'controller_actions.c'
    source = path.read_text(encoding='utf-8')
    if 'static int story_skip(void)' in source:
        return
    for before, after in (('static void act(int action, Touch *t) {', STORY_SKIP + 'static void act(int action, Touch *t) {'),
                          ('    case PAD_ACT_SKIP: skip(t); break;',
                           '    case PAD_ACT_SKIP: if (!skip(t)) traced("story skip", story_skip()); break;')):
        if source.count(before) != 1:
            raise ValueError(f'Bunker controller_actions.c changed at {before!r}')
        source = source.replace(before, after)
    path.write_text(source, encoding='utf-8', newline='\n')


def stage_desktop(mobile, work):
    from header_button import adapted_source
    from startup_backport import apply, stage_controller
    work.mkdir(parents=True, exist_ok=True)
    controller = stage_controller(mobile, work)
    if "static void look_screen(" not in controller.read_text(encoding="utf-8"):
        apply(work, "--include=controller_actions.c", SOURCE/"controller-pacing.patch")
    for name in ('free_cam.c', 'free_cam.h', 'free_cam_pose.c', 'free_cam_pose.h', 'free_cam_ui.c',
                 'battle_mods.c', 'battle_mods_ui.c'):
        (work/name).write_text((mobile/name).read_text(encoding='utf-8'), encoding='utf-8', newline='\n')
    add_player_support(work)
    camera = work/'free_cam.c'
    camera.write_text('#define REINCOMP_CAMERA_VM 1\n' + camera.read_text(encoding='utf-8'), encoding='utf-8', newline='\n')
    # On desktop the managed boundary runs the original Update first. The
    # delegate's native pointer must be a registered guest callback address.
    battle = adapted_source(work, 'battle_mods', {
        'update_original(self, m);': '(void)m;',
        'pthread_t thread;\n    if (pthread_create(&thread, NULL, install, NULL)) return -1;\n    pthread_detach(thread);\n    return 0;':
            '(void)install;\n    return look_up();',
    }, suffix='\nvoid desktop_battle_update(void *self){update_hook(self,game.update);}\n')
    ui = adapted_source(work, 'battle_mods_ui', {
        'free(type);': 'il2cpp_free(type);',
        'FIELD(action, f_method_ptr, void *) = (void *)fn;':
            'FIELD(action, f_method_ptr, void *) = desktop_arena_tap_address(fn == row_tap);',
        'static void *action_for(': 'static void row_tap(void *, Method *);\nstatic void *action_for(',
    }, 'extern void il2cpp_free(void *);\nextern void *desktop_arena_tap_address(unsigned);\n',
       '\nvoid desktop_arena_tap(unsigned row, void *target){(row ? row_tap : open_popup)(target,NULL);}\n')
    (work/'battle_mods.c').write_text(battle, encoding='utf-8', newline='\n')
    (work/'battle_mods_ui.c').write_text(ui, encoding='utf-8', newline='\n')


if __name__ == '__main__':
    stage_desktop(*map(Path, sys.argv[1:]))
