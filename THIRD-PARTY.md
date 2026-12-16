# Third-party software shipped beside the game executable

A folder to play from holds these next to `bunker-game-bootstrap.exe`. All of
their licenses allow redistribution in binary form when the license text (and,
for Apache-2.0, any NOTICE file) travels with the files. The deps zip of a
release therefore carries a `licenses/` folder with the texts named below.

| Component | Files | License | Where the text comes from |
| --- | --- | --- | --- |
| ANGLE (commit `890b5d8f`, with the patches in `third_party/angle/`) | `libEGL.dll`, `libGLESv2.dll`, `libthird_party_zlib.dll` | BSD-3-Clause, plus the licenses of the parts built into it (astc-encoder, jsoncpp, rapidjson, SPIRV-Headers, SPIRV-Tools, Vulkan headers/loader/tools, Vulkan Memory Allocator, zlib) | `licenses/angle/` (13 files, from the pinned sources) |
| GCC runtime (MinGW-w64) | `libgcc_s_seh-1.dll`, `libstdc++-6.dll` | GPL-3.0 with the GCC Runtime Library Exception | `licenses/mingw-w64/gcc-COPYING.RUNTIME` and `gcc-COPYING3`, from GCC 15.2.0 |
| winpthreads (MinGW-w64) | `libwinpthread-1.dll` | MIT and BSD-3-Clause | `licenses/mingw-w64/winpthreads-COPYING` and `COPYING.MinGW-w64-runtime.txt`, from MinGW-w64 13.0.0 |
| Firebase C++ SDK 9.6.0 | `FirebaseCppApp-9_6_0.dll` | Apache-2.0 | `licenses/firebase/LICENSE` and `NOTICES`, the SDK's own third-party notices, at tag v9.6.0 |
| gRPC C# native extension (Grpc.Core 2.26.0) | `grpc_csharp_ext.x64.dll` | Apache-2.0; it statically links BoringSSL, c-ares, zlib, upb and address_sorting | `licenses/grpc/`: gRPC's `LICENSE` and `NOTICE.txt` at tag v1.26.0, and the texts of those five at the commits that tag uses |
| zlib (inflate only) | linked into the executable | zlib license | `zlib.h` |
| Remill (headers and semantics) | linked into the executable | Apache-2.0 | Remill's `LICENSE` |
| wasmi 2.0.6, SHA-2, Rust standard library and dependencies | linked into the local field player | Apache-2.0 and other licenses listed in the notices | [Field interpreter notices](build/native_player/external_mods/field-notices.txt), included in the packaged `external_mods` directory |
| Lunar Tear server | `bunker-server.exe`, from Bunker's releases | see Bunker's `THIRD-PARTY.md` | Bunker |

## In this repository

`third_party/` holds headers, one small static library, and patches:

| Folder | From | License |
| --- | --- | --- |
| `third_party/remill-include/` | Remill | Apache-2.0 |
| `third_party/zlib/` | zlib: `zlib.h`, `zconf.h` and `libz-inflate.a`, zlib's inflate code built for MinGW-w64 | zlib license |
| `third_party/angle-include/` | ANGLE: the Khronos EGL, GLES and KHR headers | Apache-2.0 and MIT (Khronos) |
| `third_party/webview2/` | `WebView2.h` from Microsoft's Microsoft.Web.WebView2 package 1.0.2903.40 (its include of `EventToken.h` in lower case) | BSD-3-Clause (`LICENSE.txt` beside it) |
| `third_party/angle/` | This project's patches to ANGLE, with the pins of the sources it is built from | BSD-3-Clause, as ANGLE |

## The pods folder

`build/make_pods.py` makes it; nothing in it comes from the game. Each
license text is copied into its `licenses/` folder.

| Part | License |
|---|---|
| Python 3.12 embeddable package (python.org) | PSF License |
| `WebView2Loader.dll` (Microsoft.Web.WebView2 1.0.2903.40) | BSD-3-Clause |
| Bunker's Pod Programs pages (`app/`) | MIT, with Bunker's own third-party notices |
| fastapi, pydantic, starlette, uvicorn, h11, anyio, idna, click, jinja2, markupsafe, python-multipart, typing_extensions, msgpack, lz4, pycryptodome | MIT, BSD, Apache-2.0, PSF or public domain, each as its wheel states |

## Microsoft Edge WebView2 Runtime

Windows builds include Microsoft's Evergreen Bootstrapper in `pods/`.
The optional offline package includes Microsoft's unmodified x64 Fixed
Version Runtime under `WebView2/`, including its third-party notices.
The runtime and installer are separate from the SDK
loader. See Microsoft's [WebView2 Runtime distribution documentation](https://learn.microsoft.com/microsoft-edge/webview2/concepts/distribution)
and [download page and license terms](https://developer.microsoft.com/microsoft-edge/webview2/#download).
The version and SHA-256 are pinned in `build/webview2.py`.

## AMD FSR and NVIDIA DLSS

The Windows upscaler plugin uses the AMD FSR SDK 2.4.0 API headers (MIT) and
AMD's signed Vulkan loader and upscaler, which provide FSR 3.1.6 and FSR 4.1.2.
AMD distributes those two DLLs in binary form under the licence in
`third_party/fidelityfx-api/LICENSE-runtime.txt`. The Vulkan C headers come
from Khronos Vulkan-Headers v1.2.198 (Apache-2.0).

The native Linux plugin builds FSR 3.1.4 and its Vulkan backend from the
[Linux port of FidelityFX SDK 1.1.4](https://github.com/ychwch/FidelityFX-SDK-Linux/tree/2c90b7f4b877b97e5779aa4d09d338c1e29cb75c)
(MIT, `licenses/LICENSE.fidelityfx-linux.txt` in the runtime). The build
disables the unused Windows swapchain callback and permits unified GPU memory
when a dedicated heap is unavailable.

DLSS comes from NVIDIA's DLSS SDK 310.9.16 under the NVIDIA RTX SDKs licence
(`third_party/dlss/LICENSE.txt`). The build downloads the SDK's NGX headers and
static library at the pinned revision and links them into `DlssBridge.dll`
on Windows or `Fsr31.so` on Linux. It ships NVIDIA's `nvngx_dlss.dll` or
`libnvidia-ngx-dlss.so.310.9.16` unchanged. The SDK files stay outside
this repository.

## Mesa (software rendering)

Pod Programs > Display > Renderer: Software draws the game with Mesa's
llvmpipe on the CPU. The Windows release ships `opengl32.dll` and
`libgallium_wgl.dll` in `game/software/`. The two supported pairs are the
mesa-dist-win MSVC build of Mesa 26.3.1 and a [local build of Mesa
26.3.2](third_party/mesa/README.md) with sRGB window support. Both pairs are
pinned in `release.lock.json` (`mesa_llvmpipe`). Mesa is MIT-licensed (some files carry
other permissive licences), mesa-dist-win is MIT, and `libgallium_wgl.dll`
links LLVM 23.1.6 (Apache-2.0 WITH LLVM-exception) and zlib. The 26.3.2
build also links Zstandard 1.5.7 (BSD-3-Clause). The texts are in
`third_party/mesa/LICENSE.txt`. The Linux player uses the system's Mesa.

These licence texts ship in the Windows release's licenses directory.

## The browser compiler

The Windows web builder runs Remill and LLVM 18 in WebAssembly. Its compiler
kit includes the GNU Binutils 2.46.0 source archive and the script used to
build its Windows-targeting linker under `sources/`. It also includes
Pyodide 0.28.3 and the Python wheels used by Bunker's master-data patcher.
The browser reads the player's APK and master data locally when generating
the Windows executable.

## Still to check

- The 13 texts collected with ANGLE have not been checked one by one against
  the third-party parts its DLLs contain.
- The licenses of the Python packages in the pods folder are taken from the
  wheels and have not been read one by one.
- The Firebase and gRPC DLLs need the Microsoft Visual C++ runtime, which is
  not shipped: it comes with Windows updates or Microsoft's redistributable.

## The Linux runtime's `webkit` folder

`build/linux_player/bundle_webkit.py` makes it on Ubuntu 24.04; nothing in it comes from
the game. Every file is copied unchanged from an Ubuntu 24.04 package, except
`libwebkit2gtk-4.1.so.0`, in which the folder WebKit starts its helper programs from is
rewritten to one beside the library (same length, no other byte changes). The script
copies each package's Debian `copyright` file to `webkit/licenses/<package>.txt` and
writes `webkit/licenses/README.txt`: the package, its version, its source package and
the files taken from it. The sources are Ubuntu's, at those versions
(`https://launchpad.net/ubuntu/+source/<source>`). The libraries are separate shared
objects that `bunker-window` loads at run time, so a player can replace any of them.

| Part | Files | License |
|---|---|---|
| WebKitGTK 2.52.6 | `libwebkit2gtk-4.1.so.0`, `libjavascriptcoregtk-4.1.so.0`, `WebKitWebProcess`, `WebKitNetworkProcess`, `WebKitGPUProcess`, `libwebkit2gtkinjectedbundle.so` | LGPL-2.1-or-later and BSD-2-Clause, with the licenses of the parts built into it (ANGLE, Skia, libwebrtc pieces and others, all listed in its copyright file) |
| GTK 3.24.41, GLib 2.80, Pango 1.52, ATK and AT-SPI 2.52, gdk-pixbuf 2.42, libsoup 3.4, glib-networking 2.80, libsecret, libgudev, libmanette, enchant, libthai, libdatrie | `libgtk-3.so.0`, `libgdk-3.so.0`, `libglib-2.0.so.0`, `libgio-2.0.so.0`, `libgobject-2.0.so.0`, `libgmodule-2.0.so.0`, `libpango*.so.0`, `libatk*.so.0`, `libatspi.so.0`, `libgdk_pixbuf-2.0.so.0`, `libsoup-3.0.so.0`, `gio/modules/libgiognutls.so`, … | LGPL-2.1-or-later (LGPL-2.0-or-later for some) |
| Cairo 1.18, pixman | `libcairo.so.2`, `libcairo-gobject.so.2`, `libpixman-1.so.0` | LGPL-2.1 or MPL-1.1 (Cairo); MIT (pixman) |
| GStreamer 1.24 core, base libraries, selected base, good and bad plugins, Orc | `libgstreamer-1.0.so.0`, `libgst*-1.0.so.0`, `lib/gstreamer-1.0/libgst*.so` (listed in `bundle_webkit.py`), `liborc-0.4.so.0` | LGPL-2.1-or-later (GStreamer), BSD (Orc) |
| Ogg, Vorbis, libvpx | `libogg.so.0`, `libvorbis.so.0`, `libvorbisenc.so.2`, `libvpx.so.9` | BSD, see the included Ubuntu copyright files |
| ICU 74.2, harfbuzz-icu, Graphite | `libicudata.so.74`, `libicui18n.so.74`, `libicuuc.so.74`, `libharfbuzz-icu.so.0`, `libgraphite2.so.3` | Unicode License (ICU); MIT (HarfBuzz); LGPL-2.1-or-later or MPL (Graphite) |
| GnuTLS 3.8, Nettle 3.9, GMP 6.3, libtasn1, libidn2, libunistring, p11-kit, libgcrypt, libgpg-error | `libgnutls.so.30`, `libnettle.so.8`, `libhogweed.so.6`, `libgmp.so.10`, … | LGPL-2.1-or-later (GnuTLS, libtasn1, libgcrypt, libgpg-error); LGPL-3.0-or-later or GPL-2.0-or-later (Nettle, GMP, libidn2, libunistring); BSD-3-Clause (p11-kit) |
| libxml2, libxslt, SQLite, libpsl, nghttp2, Brotli, lcms2, libepoxy, libglvnd (GLES entry points), libxkbcommon, the X11 extension and Wayland libraries, libunwind, libbsd, libmd | `libxml2.so.2`, `libxslt.so.1`, `libsqlite3.so.0`, `libGLESv2.so.2`, `libXi.so.6`, … | MIT, BSD or public domain, each as its copyright file states |
| libjpeg-turbo, libpng, libwebp | `libjpeg.so.8`, `libpng16.so.16`, `libwebp*.so.*`, `libsharpyuv.so.0` | IJG and BSD-3-Clause; libpng license; BSD-3-Clause |
| systemd libraries, util-linux libraries, elfutils, D-Bus, MIT Kerberos, libselinux, libseccomp, libcap, keyutils, e2fsprogs' libcom_err, xz, lz4, bzip2, PCRE2, Hyphen | `libsystemd.so.0`, `libudev.so.1`, `libmount.so.1`, `libblkid.so.1`, `libdw.so.1`, `libelf.so.1`, `libdbus-1.so.3`, `libkrb5*.so.*`, `libgssapi_krb5.so.2`, … | LGPL-2.1-or-later (systemd, util-linux, libseccomp, keyutils); LGPL-3.0-or-later or GPL-2.0-or-later (elfutils); AFL-2.1 or GPL-2.0-or-later (D-Bus); MIT (Kerberos, libcom_err); BSD-3-Clause or GPL-2.0 (libcap); GPL/LGPL/MPL tri-license (Hyphen); public domain, BSD or MIT for the rest |

`bunker-window` itself (`build/linux_player/bunker_window/`) is this project's code. Its
starter is linked statically with the GNU C Library (LGPL-2.1-or-later): it uses nothing
but `libc.a`, and its source and build command (`build.sh`) are in this repository, which
is what relinking it with another C library needs.

## Still to check (add to the list)

- The table above summarises 91 `copyright` files; the folder that ships is the
  authority. Read the WebKitGTK one before the first release: it names every embedded
  component and none may be left out of the shipped `licenses/` folder.
- LGPL asks for the source of the exact library versions, or a written offer for it. The
  README names Ubuntu's source packages and versions; decide whether a link is enough for
  this project or the source archives should be mirrored beside the release.

## Not shipped

The game APK, its libraries (`libil2cpp.so`, `libunity.so`), its data and the
Firebase configuration read from the APK are the player's own files. A
prebuilt game executable contains code translated from those libraries.
