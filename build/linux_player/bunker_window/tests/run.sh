#!/bin/sh
# Builds bunker-window with its bundled WebKitGTK and tests it in Docker (x86-64):
#   tests/run.sh [output folder] [image]
# The bundle is made in the "build" image and run in IMAGE: "bunker-window-bare" by default,
# an Ubuntu 24.04 with an X server and Mesa but neither GTK 3 nor WebKitGTK installed.
# Screenshots and logs are left in the output folder, under the image's name.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
repo=$(cd "$here/../../../.." && pwd)
out=${1:-$here/out}
image=${2:-bunker-window-bare}
mkdir -p "$out"
out=$(cd "$out" && pwd)
docker build -q --platform linux/amd64 --target build -t bunker-window-build "$here" >/dev/null
[ "$image" != bunker-window-bare ] || docker build -q --platform linux/amd64 --target bare -t bunker-window-bare "$here" >/dev/null
docker run --rm --platform linux/amd64 --shm-size=1g -v "$repo":/src:ro -v "$out":/out bunker-window-build sh -ec '
    python3 /src/build/linux_player/bundle_webkit.py /out/runtime
    gcc -O1 /src/build/linux_player/bunker_window/tests/fake_game.c -o /out/fake_game -lX11
    cd /src/build/linux_player/bunker_window
    gcc -Wall -Wextra tests/test_pad.c -o /tmp/test_pad -lm && /tmp/test_pad
    gcc -std=c11 -D_GNU_SOURCE -O2 -Wno-deprecated-declarations tests/test_cursor.c view.c \
        -o /tmp/test_cursor $(pkg-config --cflags --libs gtk+-3.0 webkit2gtk-4.1 x11 xfixes) -ldl -lm
    Xvfb :92 -screen 0 1024x768x24 -nolisten tcp &
    export DISPLAY=:92 GDK_BACKEND=x11
    for n in $(seq 50); do xdpyinfo >/dev/null 2>&1 && break; sleep .1; done
    /tmp/test_cursor
    GDK_SCALE=2 /tmp/test_cursor
    # This host has Mesa GLES. The bare image below has desktop GL only.
    python3 tests/test_window.py /out/runtime /out/fake_game /out/renderer --renderer'
# The bundle runs from another folder than the one it was made in.
docker run --rm --platform linux/amd64 --shm-size=1g -v "$repo":/src:ro -v "$out":/out "$image" sh -ec "
    cp -r /out/runtime /opt/bunker-runtime
    missing=\$(cd /opt/bunker-runtime/webkit && for f in bin/bunker-window lib/*.so* lib/gstreamer-1.0/*.so lib/x86_64-linux-gnu/webkit2gtk-4.1/WebKit*; do LD_LIBRARY_PATH=\$PWD/lib ldd \$f; done | grep 'not found' | sort -u || true)
    [ -z \"\$missing\" ] || { echo 'The desktop lacks libraries the bundle leaves to it:'; echo \"\$missing\"; exit 1; }
    python3 /src/build/linux_player/bunker_window/tests/test_window.py /opt/bunker-runtime /out/fake_game /out/$image"
