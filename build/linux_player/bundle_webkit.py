#!/usr/bin/env python3
"""Builds bunker-window and the WebKitGTK it runs with, as a folder that can be moved.

Run on Ubuntu 24.04 x86-64 with gcc, pkg-config, libgtk-3-dev, libwebkit2gtk-4.1-dev,
glib-networking, libglib2.0-bin, gstreamer1.0-plugins-base, gstreamer1.0-plugins-good
gstreamer1.0-plugins-bad and gstreamer1.0-alsa installed (build/linux_player/bunker_window/tests/Dockerfile, stage "build"):

    python3 build/linux_player/bundle_webkit.py <runtime folder>

It writes <runtime>/bunker-window, the starter the launcher runs, and <runtime>/webkit/:
    bin/bunker-window                       the program
    lib/                                    WebKitGTK 4.1, GTK 3 and the libraries they load
    lib/x86_64-linux-gnu/webkit2gtk-4.1/    WebKit's helper programs and its injected bundle
    lib/gio/modules/                        TLS for GLib (https)
    lib/gstreamer-1.0/                      Archive audio and video playback
    share/glib-2.0/schemas/                 the settings GTK's file chooser reads
    licenses/                               the copyright file of every Ubuntu package copied from
"""
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

MULTIARCH = Path("/usr/lib/x86_64-linux-gnu")
HELPERS = MULTIARCH / "webkit2gtk-4.1"
# WebKit starts its helper programs from the folder it was built for. The folder is
# replaced in the library by one of the same length that is relative to the current
# folder; a longer or shorter text would move everything after it in the file.
BUILT_FOR = b"/usr/lib/x86_64-linux-gnu/webkit2gtk-4.1"
RELOCATED = b"././/lib/x86_64-linux-gnu/webkit2gtk-4.1"

# Libraries the desktop must provide itself. The C library and the graphics drivers
# belong to the machine, and what those drivers load must be the machine's copy too:
# a driver built against a newer libX11 or libwayland-client does not start with an older one.
# (The other Wayland libraries are only there because GTK names them; Mesa alone does not install them.)
# Fonts are read with the desktop's own fontconfig, FreeType and HarfBuzz, which follow
# its configuration, and sound goes through its PulseAudio client or ALSA.
HOST = re.compile(r"""^(
    ld-linux-x86-64 | libc | libm | libdl | libpthread | librt | libresolv | libutil | libanl | libnss_.* |
    libGL | libEGL | libGLX | libGLdispatch | libOpenGL | libdrm | libgbm | libglapi |
    libX11 | libX11-xcb | libxcb.* | libXau | libXdmcp | libXext | libXfixes | libXxf86vm | libxshmfence |
    libwayland-client | libffi | libexpat | libz | libzstd | libstdc\+\+ | libgcc_s |
    libfontconfig | libfreetype | libharfbuzz | libfribidi | libasound
)\.so(\.|$)""", re.X)


# The host's plugins cannot safely be loaded against our copy of GStreamer.
# Even a paused <audio> asks WebKit for appsink and autoaudiosink. Missing
# either can take down the web process just by opening a character page.
MEDIA_PLUGINS = (
    "coreelements", "app", "playback", "gio", "debugutilsbad", "typefindfunctions",
    "autodetect", "alsa", "pulseaudio", "audioconvert", "audiomixer", "audioresample", "interleave",
    "audiofx", "volume", "audioparsers", "wavparse", "ogg", "vorbis",
    "matroska", "vpx", "deinterlace", "videoconvertscale", "videorate", "subenc", "subparse",
)


def run(*command, **options):
    return subprocess.run([str(c) for c in command], check=True, text=True, stdout=subprocess.PIPE, **options).stdout


def closure(files):
    """The shared libraries FILES load, each by the name it is asked for."""
    found = {}
    for file in files:
        for line in run("ldd", file).splitlines():
            match = re.match(r"\s*(\S+) => (/\S+)", line)
            if match:
                found[match[1]] = Path(match[2])
    return found


def size(path):
    return sum(f.stat().st_size for f in Path(path).rglob("*") if f.is_file() and not f.is_symlink())


def licenses(sources, folder):
    """Each package's copyright file, and which package every copied file is from."""
    folder.mkdir(parents=True)
    owners = {}
    for name, source in sorted(sources.items()):
        # dpkg lists files by the path they were installed to: /lib is a link to /usr/lib.
        owner = ""
        for candidate in dict.fromkeys((source, source.resolve(), Path("/usr") / source.relative_to("/"), Path("/usr") / source.resolve().relative_to("/"))):
            found = subprocess.run(["dpkg", "-S", str(candidate)], text=True, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)
            if found.returncode == 0:
                owner = found.stdout.split(":")[0]
                break
        if not owner:
            sys.exit(f"No package owns {source}; its licence cannot be shipped.")
        owners.setdefault(owner, []).append(name)
    lines = ["Files in this folder's parent that come unchanged from Ubuntu 24.04 packages, except",
             "libwebkit2gtk-4.1.so.0: one path in it is rewritten so that WebKit finds its helper",
             "programs beside it (build/linux_player/bundle_webkit.py in reincomp). Each package's",
             "copyright file is here under the package's name. The sources are Ubuntu's, by the",
             "source package and version below (https://launchpad.net/ubuntu/+source/<source>).", ""]
    for package, names in sorted(owners.items()):
        version, origin = run("dpkg-query", "-W", "-f", "${Version}\t${source:Package} ${source:Version}", package).split("\t")
        copyright_file = Path("/usr/share/doc") / package / "copyright"
        if not copyright_file.exists():
            sys.exit(f"{package} has no copyright file.")
        shutil.copyfile(copyright_file, folder / f"{package}.txt")
        lines.append(f"{package} {version} (source: {origin}): {', '.join(sorted(names))}")
    (folder / "README.txt").write_text("\n".join(lines) + "\n", encoding="utf-8")
    return len(owners)


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    runtime = Path(sys.argv[1]).resolve()
    here = Path(__file__).resolve().parent
    bundle = runtime / "webkit"
    if bundle.exists():
        shutil.rmtree(bundle)
    lib = bundle / "lib"
    helpers = lib / "x86_64-linux-gnu" / "webkit2gtk-4.1"
    (bundle / "bin").mkdir(parents=True)
    helpers.mkdir(parents=True)

    with tempfile.TemporaryDirectory() as built:
        run("sh", here / "bunker_window" / "build.sh", built)
        shutil.copy2(Path(built) / "bunker-window-bin", bundle / "bin" / "bunker-window")
        shutil.copy2(Path(built) / "bunker-window", runtime / "bunker-window")

    # MiniBrowser is WebKit's test browser. Everything else in the folder is started by WebKit.
    programs = [p for p in HELPERS.iterdir() if p.is_file() and p.name != "MiniBrowser"]
    injected = list((HELPERS / "injected-bundle").glob("*.so"))
    tls = MULTIARCH / "gio" / "modules" / "libgiognutls.so"
    for program in programs:
        shutil.copy2(program, helpers / program.name)
    (helpers / "injected-bundle").mkdir()
    for library in injected:
        shutil.copy2(library, helpers / "injected-bundle" / library.name)
    (lib / "gio" / "modules").mkdir(parents=True)
    shutil.copy2(tls, lib / "gio" / "modules" / tls.name)
    run("gio-querymodules", lib / "gio" / "modules")

    plugins = [MULTIARCH / "gstreamer-1.0" / f"libgst{name}.so" for name in MEDIA_PLUGINS]
    missing = [p.name for p in plugins if not p.is_file()]
    if missing:
        sys.exit("Missing Archive playback plugins: " + ", ".join(missing))
    (lib / "gstreamer-1.0").mkdir()
    for plugin in plugins:
        shutil.copy2(plugin, lib / "gstreamer-1.0" / plugin.name)
    # The PulseAudio plugin adds only libpulse.so.0, which must match the
    # host's sound client and private libpulsecommon. Without it GStreamer
    # can still choose ALSA. Do not pull PulseAudio's desktop dependencies
    # into the bundle through ldd.
    media = [p for p in plugins if p.name != "libgstpulseaudio.so"]
    needed = closure([bundle / "bin" / "bunker-window", *programs, *injected, tls, *media])
    # WebKit draws with OpenGL ES, which libepoxy opens by name when it is first used. A desktop
    # with OpenGL alone does not install this library; it only passes the calls to the driver.
    gles = MULTIARCH / "libGLESv2.so.2"
    needed[gles.name] = gles
    needed.update(closure([gles]))
    everything = sum(p.stat().st_size for p in needed.values()) + size(HELPERS)
    kept = {name: path for name, path in needed.items() if not HOST.match(name)}
    for name, path in kept.items():
        shutil.copyfile(path, lib / name)
        os.chmod(lib / name, 0o755)

    webkit = lib / "libwebkit2gtk-4.1.so.0"
    data = webkit.read_bytes()
    assert len(BUILT_FOR) == len(RELOCATED)
    if not data.count(BUILT_FOR):
        sys.exit("libwebkit2gtk-4.1 does not name its helper folder as expected; the bundle would not start.")
    webkit.write_bytes(data.replace(BUILT_FOR, RELOCATED))

    # GTK's file chooser stops the program when its settings schema is missing.
    with tempfile.TemporaryDirectory() as schemas:
        for schema in Path("/usr/share/glib-2.0/schemas").glob("org.gtk.Settings.*.gschema.xml"):
            shutil.copy2(schema, schemas)
        target = bundle / "share" / "glib-2.0" / "schemas"
        target.mkdir(parents=True)
        run("glib-compile-schemas", "--strict", f"--targetdir={target}", schemas)
    # PNG and JPEG are read by gdk-pixbuf itself. The desktop's other loaders were built for its own copy.
    (lib / "gdk-pixbuf").mkdir()
    (lib / "gdk-pixbuf" / "loaders.cache").write_text("# No loader modules: PNG and JPEG are built in.\n", encoding="utf-8")

    sources = dict(kept)
    sources.update({p.name: p for p in programs + injected + [tls] + plugins})
    packages = licenses(sources, bundle / "licenses")

    after = size(bundle) + (runtime / "bunker-window").stat().st_size
    host = sorted(name for name in needed if HOST.match(name))
    print(f"libraries loaded by WebKitGTK, GTK and bunker-window: {len(needed)}, {everything / 1e6:.1f} MB with WebKit's programs")
    print(f"left to the desktop ({len(host)}): {' '.join(host)}")
    print(f"bundled: {len(kept)} libraries from {packages} packages, {after / 1e6:.1f} MB in {runtime}")
    largest = sorted(((p.stat().st_size, p.name) for p in lib.iterdir() if p.is_file()), reverse=True)[:6]
    print("largest: " + ", ".join(f"{name} {bytes_ / 1e6:.1f} MB" for bytes_, name in largest))


if __name__ == "__main__":
    main()
