#!/bin/sh
# Builds bunker-window (GTK 3, WebKitGTK 4.1) and its starter into the folder given.
# bundle_webkit.py calls this on Ubuntu 24.04 and puts the two beside the bundled WebKit.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
out=${1:?usage: build.sh <output folder>}
mkdir -p "$out"
${CC:-gcc} -std=c11 -D_GNU_SOURCE -O2 -Wall -Wextra -Wno-unused-parameter -Wno-deprecated-declarations \
    "$here/main.c" "$here/view.c" "$here/game.c" -o "$out/bunker-window-bin" \
    $(pkg-config --cflags --libs gtk+-3.0 webkit2gtk-4.1 x11) -ldl -lm
${CC:-gcc} -std=c11 -D_GNU_SOURCE -O2 -Wall -Wextra -static "$here/stub.c" -o "$out/bunker-window"
