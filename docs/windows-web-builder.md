# Windows web builder

Choose **Windows** on [Bunker's web builder](https://veritr1x.github.io/bunker/).
Select the original Global 3.7.1 ARM64 APK and `20240404193219.bin.e`, or the
[Japanese APK](japanese-desktop.md) and `20240405123139.bin.e` when JP is available.
Click **Build**. The browser verifies both files and assembles the player locally.
Keep `NierReincarnation.exe` with its matching `.pak` (`NierReincarnationJP`
for JP). Open the EXE and select the resource dump in Bunker's launcher.

On Windows, the launcher checks whether the game cache and imported resources
can share hardlinks, then starts the player. It checks or builds the resource
catalog index in the background. Existing cache files keep their contents and
any hardlinks they already have. When a scene needs a missing file, the game
fetches it from the local Bunker server and may show a data-download prompt.
Once the index is ready, the player links newly downloaded files to matching
imported files on the same volume. Translated or modified files keep their own
contents. Converted Windows bundles have a separate cache.

## Publishing a tested runtime

The version-matched public compiler and player kit is a ZIP asset on the
Bunker release. The translated runtime comes from an EXE verified in gameplay
with that kit. To extract its compressed parts and installation checksums, run
the following command with Python 3.11 or later.

```powershell
python recompiler/web/prepare_runtime_pack.py --exe "<verified-player.exe>" --exe-sha256 <sha256> --kit <kit-directory>/kit.json --out <new-runtime-directory>
```

Place only the generated `runtime.json` and `runtime.partNNN` files at the
root of `veritr1x/reincomp-private-archive`. Record its commit, the manifest
SHA-256, the compiler ZIP filename and its SHA-256 in Bunker's
[`web/windows-release.json`](https://github.com/veritr1x/bunker/blob/main/web/windows-release.json).
The Pages workflow reads the selected revision with a read-only deploy key.
It verifies the pack against the matching kit and serves the selected runtime
parts publicly. Player APKs, master data, saves and resource dumps stay on
the player's device.

### RecompLauncher release packages

Record the same runtime manifest SHA-256 in `portable.runtimeManifestSHA256`
in reincomp's `release.lock.json` before tagging. The release workflow packages
the Windows player and native Linux runtime for RecompLauncher once the matching
Pages build and native runtime are public. If either is published later, run
**RecompLauncher packages** with the release tag. Each archive includes its
platform's `recomplauncher.json`. The packager takes its dependencies from
the pinned public releases and accepts local copies for testing.

## Checking a kit before publishing

`assemble_kit.py` refuses a player package whose emblem recipe and
`GameAssembly.dll` disagree. To check an existing kit directory or compiler
ZIP, run the following command.

```powershell
python recompiler/web/check_player.py <kit-directory-or-zip>
```

Then build an EXE from the staged site and install it in an empty folder.
The command exits with an error when the first-launch installation fails.

```powershell
"Nier Reincarnation.exe" -prepare 2> error.txt
```

## Testing a first build

On Windows, run the following command using Node.js 22 or later and Microsoft
Edge. Use a new run directory under an existing parent. The test creates a
fresh Edge profile, verifies empty browser storage, disables the HTTP cache,
clicks Build, and verifies the downloaded EXE against the reference SHA-256.
Timing and output details are saved in `result.json` in the run directory.

```powershell
node recompiler/web/tests/cold-build.cjs https://veritr1x.github.io/bunker/ <original.apk> <master.bin.e> <new-run-directory> <verified-exe-sha256>
```

For an unpublished site, supply its local directory as the first argument.
The local test also checks that a corrupted runtime part is rejected.
