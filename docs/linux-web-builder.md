# Native Linux web build

Select **Linux** in Bunker's web builder and supply the original Global 3.7.1
ARM64 APK and `20240404193219.bin.e`. The browser checks both files, patches
the master and metadata locally and produces `NieR-Reincarnation-Linux-x86_64.tar`.

For [Japanese builds](japanese-desktop.md#linux), supply the Japanese 3.7.1
ARM64 APK with `20240405123139.bin.e`. The corresponding names below are
`NieR-Reincarnation-JP-Linux-x86_64.tar`, `reincomp-linux-jp-x86_64-<version>.tar.gz`
and `.reincomp-jp`. Keep each edition in its own directory.

Extract the TAR on an x86-64 Linux filesystem with executable permissions.
Run `./Play.sh` in the extracted folder. On a desktop, Bunker opens its
window when the runtime has the window helper (`bunker-window`). Click
**Choose** and select a resource archive (.zip or .7z) or the imported
folder containing `assets/revisions`. Click **Deploy** to prepare the files
and start Unity. Later launches remember the library.

Use `./Play.sh --launcher` to explicitly request the window, including
when supplying Unity arguments. `./Play.sh --no-launcher` starts directly.
Headless sessions and runtimes without the window helper start directly
too. Use `--dump "/path/to/archive"` or `--assets "/path/to/library"` for
the first direct launch.

`Play.sh` starts the launcher in the runtime, the same program as on
Windows. It runs Lunar Tear, serves the Bunker page and Pod Programs
during play, and writes its logs (`server.log`, `game.log`, `player.log`,
`pods.log`) in `.reincomp`.

**Update and restart** in the Bunker page updates the installation in place.
The launcher downloads the new release's runtime and checks its SHA-256
against the release's own `release.lock.json`, patches the metadata and the
master data again from `game.apk` and `original-master.bin.e`, takes
`Play.sh` and the notices from Bunker's site, and moves everything into place
only when all of it has passed. The save, the game files and the settings
stay. A failed or interrupted update leaves the installation as it was. An
installation built before `original-master.bin.e` was part of the download
is updated with a new build from the web builder instead.

Bunker's **Display** page sets the window size, the window mode and the frame
rate as on Windows. Unity's own `-screen-*` arguments after `--` replace them
for that start.

In a runtime with upscalers, open **Pod Programs → Display**, choose **GPU**
and select **AMD FSR 3.1** or **NVIDIA DLSS**. Save and restart the game.
Use **Native AA** for full-resolution anti-aliasing (DLAA with DLSS) or
**Quality** to render fewer pixels. An upscaler takes priority over
supersampling. **Off** keeps the original renderer.

Both upscalers need OpenGL 4.5 and Vulkan on the same GPU with external
memory sharing. DLSS needs a GeForce RTX GPU and the NVIDIA Linux driver.
If NGX cannot start on an NVIDIA GPU, the plugin tries FSR 3.1. If the
driver cannot share textures, the game resumes native rendering.
Check `.reincomp/fsr31.log` for the active upscaler, render size or failure.

The first launch downloads a versioned native runtime from the reincomp
release and checks its SHA-256. The archive includes the native Unity
player, the translated x86-64 game code in `GameAssembly.so`, the Bunker
server, the launcher, Pod Programs and the Python asset converter. For offline setup, place
the matching `reincomp-linux-x86_64-<version>.tar.gz` release asset beside
`Play.sh` before running it. Keep the installation in a writable folder.
The local server stores its save in `.reincomp/save`.

The asset server listens on port 8080 by default. In Bunker, open
**⋮ → Modify server**, enter an asset port and click **Save**. Run `./Play.sh --server-ports`
to see the ports and choose a new asset port. You can also save a choice directly
with `./Play.sh --server-ports 11945`. The next launch uses port 11945 for
assets, 11868 for the game and 6865 for accounts. Use
`./Play.sh --server-ports default` to restore the defaults.
`REINCOMP_BUNKER_PORT_OFFSET` overrides the saved setting for that launch. To request
a 1280 × 720 window, run
`./Play.sh -- -screen-width 1280 -screen-height 720 -screen-fullscreen 0`.
The native launcher currently uses the game's frame-rate setting.

During play, Ctrl+B, Xbox View or PlayStation Options opens Bunker over
the game; press it again to return. The Bunker window and its web engine
(WebKitGTK) are part of the runtime, so no GTK, WebKit or Python packages
are needed from the system. They need glibc 2.38 or newer and an X11 or
XWayland session; without them the game starts directly. Archive voice samples
use the bundled GStreamer plugins with the desktop's PulseAudio client or ALSA.
The launcher and in-game Bunker panel use shared memory to display WebKit frames.
If an older build opens a blank window and logs `Failed to create GBM buffer` or
`DRM_IOCTL_MODE_CREATE_DUMB`, close it and run
`WEBKIT_DMABUF_RENDERER_FORCE_SHM=1 ./Play.sh` from the game folder.
This keeps the game's renderer and Archive WebGL enabled. To try WebKit's
automatic buffer selection on the new build, set the same variable to `0`.

Bunker uses the system's OpenGL ES library (`libGLESv2.so.2`) for accelerated
drawing and Archive 3D previews. If the library is missing, Bunker starts in
2D. If an accelerated web process crashes, Bunker retries the page once in
2D and opens new views in that mode until you quit. To start in 2D yourself,
run `BUNKER_WINDOW_GPU=0 ./Play.sh`. This leaves the game's renderer unchanged.

If an older build logs `No provider of glViewport found` after a graphics
library update, close the game and launcher and run
`WEBKIT_DISABLE_COMPOSITING_MODE=1 BUNKER_WINDOW_GPU=0 ./Play.sh` from the
game folder. Update the Linux runtime to restore Archive 3D previews.

If the game flashes between light and dark frames on WSL with Mesa D3D12,
try `GALLIUM_THREAD=0 ./Play.sh` on an older build. The new launcher sets this
for the GPU player when D3D12 is selected or WSL exposes `/dev/dxg` and no
other driver was selected. The game still uses the GPU. An explicit
`GALLIUM_THREAD` setting takes precedence. To compare with threaded rendering,
use `GALLIUM_THREAD=1 ./Play.sh`.

The tested configuration is Ubuntu 24.04 x86-64 with OpenGL, OpenSSL 3 and
`libsecret-1-0`. Story and Archive movies use FFmpeg with the VP8 and Vorbis encoders
(`sudo apt install ffmpeg` on Ubuntu). The first play converts each movie
for Unity and saves it in `reincomp-movies-v1` under the game's Unity data
directory. The Archive caches its own WebM copy of each selected movie in
`.reincomp/archive/movies`. Later plays reuse the copies. The launcher uses Bash, curl, flock,
tar and sha256sum.

## Preparing a release

On Linux, use the full gameplay-tested stage and a relocatable
python-build-standalone CPython 3.12.14 install. Use its Python to build the
converter and Pod Programs wheels. `web_runtime.py` needs Python 3.10 or newer
with pip, Go 1.25, and a Bunker checkout prepared with its `scripts/prepare.py`.
The packager compiles the launcher, Archive helper and desktop-patched Bunker
server. `--game-plan` is the browser kit's `game-plan.json`, whose
metadata patch an update applies. `--window` is the folder
`build/linux_player/bundle_webkit.py` makes (`bunker-window` and `webkit/`).
Rebuild that folder when updating from 1.1.0. Its old `webkit/lib/libGLESv2.so.2`
can conflict with the desktop's `libGLdispatch.so.0`.
`bunker_runtime.py` adds the same Bunker parts to an
unpacked runtime, for testing a change to them.

By default `web_runtime.py` builds the [Linux upscaler plugin](../BUILDING.md#linux)
and packages it in `tools/` beside the Display page. Pass `--upscaler-work DIR`
to reuse a build cache, or `--without-upscalers` for a runtime without
these optional dependencies.

```sh
"$python_prefix/bin/python3" -m pip wheel -r build/linux_player/converter-requirements.txt \
    -r build/linux_player/pods-requirements.txt -w "$wheels"
python3 build/linux_player/web_runtime.py --stage "$tested_player" \
    --assembly-sha256 "$tested_game_assembly_sha256" \
    --python-prefix "$python_prefix" --wheels "$wheels" --bunker "$bunker_checkout" \
    --game-plan "$browser_kit/game-plan.json" --window "$window_bundle" \
    --remill-license "$toolchain/LICENSE.remill.txt" --out "$artifacts"
```

For JP, use the Japanese kit's game plan and the tested JP assembly.
The resulting `linux-jp-release.json` goes to [the JP release packer](../release/README.md#japanese-desktop-files).

For Global, copy the generated `linux-release.json` to Bunker's `web/`. Build a local
Pages site using its normal inputs and the additional
`--linux-release web/linux-release.json` argument. Test it with a fresh
browser profile.

```sh
node recompiler/web/tests/cold-build.cjs "$site" "$apk" "$master" "$new_run_dir" --linux
```

Extract the browser download and run its launcher with the candidate
runtime archive beside it. Publish the **runtime archive** as an asset on
the matching reincomp release. The browser download contains the player's
own game files and stays local. Bunker's Pages workflow enables the Linux
option when the public runtime name, size and SHA-256 match the pin and the
desktop kit matches both release versions.
