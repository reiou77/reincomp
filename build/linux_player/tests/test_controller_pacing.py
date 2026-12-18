"""Exercise the pinned desktop controller against Bunker's mock Unity scene."""
from pathlib import Path
import runpy
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[1] / "native_player"))
from mod_player import stage_desktop

# Drive a monotonic clock without sleeping. Count the expensive calls instead
# of pretending a mock scene reproduces a particular GPU's frame time.
CLOCK = r'''
#include <assert.h>
#include <time.h>
static int rate, tick, searches, calls, allocations, prompt;
static char icon[3];
static void *icons[] = {icon, icon+1, icon+2};
static int visits, available = 1, tapped;
int test_clock(clockid_t id, struct timespec *out) {
    assert(id == CLOCK_MONOTONIC);
    out->tv_sec = 10 + tick / rate;
    out->tv_nsec = 1000000000LL * (tick % rate) / rate;
    return 0;
}
'''
BODY = r'''
    rate = atoi(argv[1]);
    bunker_pad_prepare(resolve);
    int peak = 0, checks = 0, quiet = 0;
    for (tick = 0; tick < 11 * rate; ++tick) {
        PadState pad;
        searches = calls = 0;
        bunker_pad_state(&pad);
        bunker_pad_frame(NULL, 0);
        if (tick < rate) continue;
        if (searches > peak) peak = searches;
        checks += searches;
        if (!calls) ++quiet;
    }
    printf("%d FPS, 10 seconds: %d searches, peak %d/frame, %d quiet frames\n",
           rate, checks, peak, quiet);
    assert(peak == 2);
    assert(checks >= 220 && checks <= 244);
    assert(quiet >= 10 * rate - 122);
    assert(allocations == 0); // No pointer or raycast list for an empty field.
    // Actual input still reaches Unity immediately between background checks.
    calls = 0;
    bunker_pad_request(PAD_BTN_B);
    bunker_pad_frame(NULL, 0);
    assert(calls && lookups("OutGameAndroidBackKey"));
    // Force a complete state refresh after a long gap.
    tick += rate;
    searches = 0;
    bunker_pad_frame(NULL, 0);
    assert(searches == 6);
    // A prompt becomes visible and goes away. The only allocation pair
    // belongs to the visible prompt's coverage check.
    PadState pad;
    for (prompt = 1; prompt >= 0; --prompt) {
        tick += rate;
        allocations = 0;
        bunker_pad_state(&pad);
        bunker_pad_frame(NULL, 0);
        bunker_pad_state(&pad);
        assert(pad.confirm == prompt);
        assert(allocations == 2 * prompt);
    }
    // Only the last prompt has a tap action. A fresh scan checks all three,
    // then each background scan revalidates that one candidate.
    prompt = 3;
    available = 4;
    for (int scan = 0; scan < 3; ++scan) {
        tick += rate;
        visits = 0;
        bunker_pad_state(&pad);
        bunker_pad_frame(NULL, 0);
        bunker_pad_state(&pad);
        assert(pad.confirm && visits == (scan ? 1 : 3));
    }
    // A press must use the original priority even if the hint is still valid.
    available = 5;
    bunker_pad_request(PAD_BTN_A);
    bunker_pad_frame(NULL, 0);
    assert(tapped == 1);
    // Invalidate the hint, then shrink the array and remove the last action.
    for (int n = 3; n > 0; --n) {
        tick += rate;
        prompt = n;
        available = n == 1 ? 0 : 2;
        bunker_pad_state(&pad);
        bunker_pad_frame(NULL, 0);
        bunker_pad_state(&pad);
        assert(pad.confirm == (n > 1));
    }
'''


def main(bunker):
    core = bunker / "android/app/src/main/cpp"
    world = runpy.run_path(str(bunker / "android/tools/test_controller_frame.py"))["WORLD"]
    instrument = world.replace("static int kinds;", CLOCK + "\nstatic int kinds;")
    instrument = instrument.replace("const char *name = m->pointer;", "++calls; const char *name = m->pointer;")
    instrument = instrument.replace('if (!strcmp(name, "FindObjectsOfType")) {',
                                    'if (!strcmp(name, "FindObjectsOfType")) { ++searches;')
    instrument = instrument.replace('static void *object_new(void *k) {',
                                    'static void *object_new(void *k) { ++allocations;')
    instrument = instrument.replace('static uintptr_t length(void *a) {', '''static uintptr_t length(void *a) {
    if (a == icons) return prompt;''')
    instrument = instrument.replace('return screen;', '''return screen;
        if (prompt && !strcmp(kind, "AccessIconAction")) return icons;''', 1)
    instrument = instrument.replace('if (obj == &splash &&', '''
    for (int i = 0; i < prompt; ++i) if (obj == icons[i]) {
        if (!strcmp(name, "get_isActiveAndEnabled")) return &yes;
        if (!strcmp(name, "get_OnDisableTouch")) return NULL;
        if (!strcmp(name, "Invoke")) tapped = i + 1;
    }
    if (obj == &splash &&''', 1)
    instrument = instrument.replace('if (obj == &table &&', '''
    for (int i = 0; i < prompt; ++i) if (obj == icons[i]) {
        if (!strcmp(f, "_isVisible")) *(uint8_t *)out = 1;
        if (!strcmp(f, "_currentAccessIconParameter")) { ++visits; *(void **)out = obj; }
        if (!strcmp(f, "OnTap") && (available & (1 << i))) *(void **)out = obj;
    }
    if (obj == &table &&''', 1)
    instrument = instrument.replace("int main(void)", "int main(int argc, char **argv)")
    with tempfile.TemporaryDirectory() as tmp:
        dest = Path(tmp)
        stage_desktop(core, dest)
        (dest / "test.c").write_text(instrument.replace("%s\nreturn 0;", BODY + "\nreturn 0;"))
        subprocess.run(["cc", "-std=gnu11", "-O2", "-Dclock_gettime=test_clock", "-I", core,
                        dest / "test.c", dest / "controller_actions.c", core / "controller_rules.c",
                        "-lm", "-o", dest / "controller"], check=True)
        for rate in (60, 90, 120):
            subprocess.run([dest / "controller", str(rate)], check=True)


if __name__ == "__main__":
    main(Path(sys.argv[1]).resolve())
