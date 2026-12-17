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
static int rate, tick, searches, calls;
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
'''


def main(bunker):
    core = bunker / "android/app/src/main/cpp"
    world = runpy.run_path(str(bunker / "android/tools/test_controller_frame.py"))["WORLD"]
    instrument = world.replace("static int kinds;", CLOCK + "\nstatic int kinds;")
    instrument = instrument.replace("const char *name = m->pointer;", "++calls; const char *name = m->pointer;")
    instrument = instrument.replace('if (!strcmp(name, "FindObjectsOfType")) {',
                                    'if (!strcmp(name, "FindObjectsOfType")) { ++searches;')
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
