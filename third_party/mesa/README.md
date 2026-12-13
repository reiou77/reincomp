# Windows software rendering

Mesa 26.3.1 accepts `GL_FRAMEBUFFER_SRGB` but sends linear scene colors to
the window on llvmpipe. [Mesa 26.3.2](https://docs.mesa3d.org/relnotes/26.3.2.html)
includes the [GDI display target fix](https://gitlab.freedesktop.org/mesa/mesa/-/commit/7a320c19fdb0bb0cc06330137e10cf07d03fadb3).
The additional [WGL extension change](https://chromium.googlesource.com/external/gitlab.freedesktop.org/mesa/mesa/%2B/e29e7ce473e41c27519f9ff39380473c6d3d9868)
lets programs query sRGB pixel formats. Unity already enables sRGB writes
for the scene, so this package uses the unpatched 26.3.2 release.

## Install or roll back

1. Close the player and launcher. Save a copy of the existing `game/software`
   directory outside the installation.
2. Extract `mesa-26.3.2-windows-x64.zip` in the Windows installation directory
   containing `game` and `licenses`. Replace both DLLs in `game/software`.
   Leave Windows system files and the files beside the player executable alone.
3. Start the game with **Pod Programs → Display → Renderer → Software**.
   Check `data/player.log` for `llvmpipe` and `Mesa 26.3.2`. A GPU renderer
   uses a different driver. To roll back, close the game and restore the saved
   DLL pair.

## Package a Windows build

The local x64 build is an optional input. Supply the extracted `game/software`
folder via `--software-renderer` or the desktop release machine's
`software_renderer` JSON property. Both hashes must match the same pair in
`release.lock.json`. The build reuses the previous kit's pair when pinned.
The public archive fallback remains mesa-dist-win 26.3.1 until a tested
Windows binary release with the fix is available.

## Build provenance

The `mesa_llvmpipe.srgb` entry pins the [Mesa source archive](https://archive.mesa3d.org/mesa-26.3.2.tar.xz)
and the two output DLLs separately. The source archive contains no DLLs.
The build used Windows x64, MSVC 14.44.35207 headers and runtime libraries,
Windows SDK 10.0.19041.0, Python 3.12, Meson 1.12.1, Ninja 1.13.2, WinFlexBison
2.5.26 and the [LLVM 23.1.6 Windows MSVC distribution](https://github.com/llvm/llvm-project/releases/tag/llvmorg-23.1.6)
for clang-cl, lld-link and static LLVM. Mesa's zlib wrap provides zlib 1.3.1.
LLVM also needs [Zstandard 1.5.7](https://github.com/facebook/zstd/releases/tag/v1.5.7)
built as a static library with `/MT`.

Use a **private copy** of LLVM for the build. Exclude its optional rpmalloc
object so Mesa and the Windows aligned allocation routines both use the CRT
heap. Mixing them caused a crash in shader linking during player startup.

```powershell
llvm-ar d llvm/lib/LLVMSupport.lib lib/Support/CMakeFiles/LLVMSupport.dir/rpmalloc/rpmalloc.c.obj
```

With the private LLVM's `bin` first on PATH, use the LLVM dependency
definition below as `mesa-26.3.2/subprojects/llvm/meson.build`. Place the
Zstandard build tree at `zstd-build` alongside the Mesa source directory.

```meson
project('llvm','cpp',version:'23.1.6')
cfg = find_program('llvm-config')
libs = run_command(cfg, '--libfiles', 'native','core','executionengine','mcjit','orcjit','passes','lto', check:true).stdout().strip().split()
dep_llvm = declare_dependency(
  include_directories: include_directories(run_command(cfg,'--includedir',check:true).stdout().strip(),is_system:true),
  link_args: libs + ['psapi.lib','shell32.lib','ole32.lib','uuid.lib','advapi32.lib','ws2_32.lib','ntdll.lib',meson.project_source_root() / '../../../zstd-build/lib/zstd_static.lib'],
  version:meson.project_version()
)
```

With zlib's source and wrap patch in `subprojects/packagecache`, configure
and build from the parent directory of the Mesa sources.

```powershell
$env:CC = $env:CXX = 'clang-cl'
$env:CC_LD = $env:CXX_LD = 'lld-link'
meson setup b32 mesa-26.3.2 -Dc_link_args=/Brepro -Dcpp_link_args=/Brepro `
    --buildtype=release -Db_ndebug=true -Db_vscrt=mt -Dgallium-drivers=llvmpipe `
    -Dvulkan-drivers= -Dplatforms=windows -Dglx=disabled -Degl=disabled `
    -Dgles1=disabled -Dgles2=disabled -Dopengl=true -Dllvm=enabled `
    -Dshared-llvm=disabled -Dgallium-va=disabled -Dgallium-mediafoundation=disabled `
    -Dbuild-tests=false -Dzstd=disabled --force-fallback-for=llvm,zlib `
    --wrap-mode=nodownload -Ddefault_library=static -Dspirv-tools=disabled
ninja -C b32
```

The outputs are under `b32/src/gallium/targets`, in `libgl-gdi` and `wgl`.
Changing the toolchain can change the hashes. Test a new pair before
updating the pins. A hidden window with an 8-bit RGBA back buffer should
read back linear RGB (0.50, 0.18, 0.04) as approximately (188, 118, 56)
when sRGB writes are enabled and (128, 46, 10) when disabled. Also check
an in-game scene and its dialogue against GPU rendering.

## Regression check

From the repository root, point `$pair` at a **test copy** of both DLLs.
Compile the probe with MinGW-w64 beside them so Windows loads that pair.

```powershell
g++.exe -O2 -static third_party/mesa/check_srgb.cpp -o "$pair/check_srgb.exe" -lopengl32 -lgdi32
& "$pair/check_srgb.exe"
```

Exit code 0 means both samples passed. Code 1 indicates incorrect color
output. Code 2 indicates that the probe could not initialize llvmpipe.
