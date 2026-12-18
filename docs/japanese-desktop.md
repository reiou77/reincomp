# Japanese 3.7.1 on Windows and Linux

Use a builder that includes Japanese support. The desktop builder reads the
original APK and master data on your computer. It checks both SHA-256 hashes
and selects the corresponding native runtime. A renamed original works. A
modified APK, a previously patched master or files from different editions
will fail validation.

| Original 3.7.1 ARM64 APK | APK size in bytes | Original master data | Master size in bytes |
| --- | ---: | --- | ---: |
| Japanese · `com.square_enix.android_googleplay.nierspjp` | 254,131,762 | `20240405123139.bin.e` | 7,584,512 |
| Global · `com.square_enix.android_googleplay.nierspww` | 263,571,029 | `20240404193219.bin.e` | 7,801,104 |

The [profile list](../game/regions.json) contains the full hashes. Use
`Get-FileHash` on Windows or `sha256sum` on Linux to check a local copy.
An existing Global-only builder needs a JP-enabled release before it can
accept this pair. The Android and iOS builders have separate release inputs.

## Windows

1. Choose **Windows**, select the Japanese APK and `20240405123139.bin.e`,
   and click **Build**.
2. Save `NierReincarnationJP.exe` and `NierReincarnationJP.pak` together in
   a writable folder. Start the EXE. The one-file build from source is
   called `Nier Reincarnation JP.exe` and has the data embedded.
3. In Bunker, select the Android resource dump or an imported resource
   library and choose **Deploy**. Keep the library available while playing.

To reuse an existing library from the command line, run
`NierReincarnationJP.exe -assets "D:\library"` where the folder contains
`assets\revisions`. The JP launcher links the resources and keeps a separate
editable master under `.bunker-player-jp\data\libraries` for each library.
Keep using the same path to retain those edits.

The game can show a download confirmation (ダウンロード確認) when it
needs chapter data for the first time. With the local server running, choose
**はい** and then **OK** to load the files from your resource library.

## Linux

Choose **Linux** with the same input pair. Extract the TAR on a writable
x86-64 Linux filesystem with executable permissions.

```sh
tar -xf NieR-Reincarnation-JP-Linux-x86_64.tar
cd "NieR Reincarnation JP"
./Play.sh
```

The web download fetches and checks the matching
`reincomp-linux-jp-x86_64-<version>.tar.gz` on first use. The offline builder
includes that archive in the TAR. Supply the Android resources in Bunker or
use `./Play.sh --dump "/path/to/resource_dump_android.7z"`. See the
[Linux requirements](linux-web-builder.md) for display and audio support.

## Offline builder and RecompLauncher

Extract `reincomp-builder-jp-<version>.zip` (Japanese only) or
`reincomp-builder-both-<version>.zip` (both editions). Open
`reincomp-builder.exe` or `./reincomp-builder`. The two-file Windows player
or Linux TAR is written under `output`. For a headless build with Edge,
Chrome or Chromium installed, run the following from the extracted folder.

```sh
./reincomp-builder --apk game.apk --master 20240405123139.bin.e --platform linux
```

For [RecompLauncher](setup.md#recomplauncher), use `reincomp-jp-<version>-windows-x64.zip` or
`reincomp-jp-<version>-linux-x64.tar.gz`. Extract the package in its own
directory, add the build and select the Japanese 3.7.1 ARM64 APK and
`20240405123139.bin.e` in **Easy Setup**.

## Saves and updates

| Edition | Windows portable data | Linux state |
| --- | --- | --- |
| Global | `.bunker-player` | `.reincomp` |
| Japanese | `.bunker-player-jp` | `.reincomp-jp` |

Keep each installation in its own directory, especially on Linux where both
editions have a `Play.sh` and `game.apk`. A new Japanese install starts with
its own save and Unity preferences. Switching the language in a Global player
keeps that installation Global. To play on an external server, select one
using the same edition. Running two local servers at once needs different
[server ports](setup.md#server-ports).

Updates use the original pair saved at install time. The updater waits for
a release with a matching region and verifies the runtime and patched data
before replacing the player. Keep the original files and take a save backup
before changing installations. The server uses a fixed internal master
filename for both editions. Leave it in place.

## Building from source

Install the [portable player prerequisites](../BUILDING.md#build-the-portable-exe).
Pass the Japanese originals to the same command. The input hashes select
`work-jp`, a Japanese ABI, game plan, patches, entry points, linker recipe,
launcher and kit under `work-jp/site/windows-jp`.

```powershell
python build/portable.py --apk "game-jp.apk" --master "20240405123139.bin.e" --unity-player "D:\Unity\win64_nondevelopment_il2cpp" --llvm "D:\LLVM\bin" --out "D:\build-jp"
```

The native compiler is the default. For a local development build, add
`--shards <object-cache> --check 4 --development`. Use `--native <tools>`
to override the compiler directory or `--browser` for a browser build.
This compares sampled shards, special methods and the linked runtime against
the browser tools. The development flag reports a new EXE digest while the
original game checks remain active. Use the default verification on a
published tag.

To import resources at build time, use the folder builder. It calls the same
portable compiler and prepares the installation before exposing
`D:\build-jp\reincomp-jp\reincomp.exe`.

```powershell
python build/from_apk.py --apk "game-jp.apk" --master "20240405123139.bin.e" --assets "resource_dump_android.7z" --unity-player "D:\Unity\win64_nondevelopment_il2cpp" --llvm "D:\LLVM\bin" --out "D:\build-jp"
```

To reuse a verified one-file JP build instead of recompiling, add
`--no-download --jp-player "D:\build-jp\Nier Reincarnation JP.exe"`.
This checks the release digest before running the installer. For an unreleased
candidate specify `--jp-lock path/to/jp.lock.json`. The JP portable kit
supplies its own native dependencies and server. The legacy component
override flags are specific to the Global build.

For a full native Linux build, set `install` to the extracted JP player,
`unity` to the Linux Unity module with symbols, and `bunker` to the matching
prepared Bunker checkout. Use the [Linux toolchain](../BUILDING.md).

```sh
python3 build/linux_player/build_game_assembly.py \
  --lib "$install/data/native/libil2cpp.so" --unity "$unity" --bunker "$bunker" \
  --toolchain build-output/linux-tools --heads game/jp/heads-il2cpp.txt \
  --out build-output/linux-jp-assembly --shards build-output/linux-jp-shards
```

Use that `GameAssembly.so` and the same JP installation with
`build/linux_player/stage.py`. Follow the [runtime packaging steps](linux-web-builder.md)
with the JP `game-plan.json`. The packer checks the assembly region and
writes `linux-jp-release.json`. For the release sequence and local site
checks, see [Publishing the JP desktop files](../release/README.md#japanese-desktop-files).

Run `python release/test_jp.py` to check plans, guest addresses and release
metadata. Set `REINCOMP_JP_APK` and `REINCOMP_JP_MASTER` to the originals for
the optional input test. Run launcher tests with and without `-tags=reincomp_jp`.
