# Desktop release tool

`release/desktop.py` builds a reincomp desktop release on the Windows release
machine, in place of the scripts that used to be copied and edited for each
release. It runs `build/portable.py`'s steps in release mode: every
project-owned file is rebuilt from this checkout and the pinned Bunker release,
nothing is swapped in by hand, and the result is compared with the previous
release.

## Before a release

1. Commit the release's changes on `main`.
2. Bump `launcher/VERSION` (the launcher embeds it).
3. Point `bunker.lock.json` at the Bunker release to ship (`release`, `commit`).
   Leave `browserKit` and `release.lock.json` alone: they still describe the
   previous release, which is what the new one is compared with.

## Run

Run it as the user who owns the checkout. A checkout or worktree created over
an elevated SSH session is owned by Administrators, and git then refuses it to
a scheduled task running as your own account: create it from your own session,
or give it back with `icacls <folder> /setowner <computer>\<user> /T` (and the
same for `.git\worktrees` of the main checkout).

```
python release/desktop.py check 0.6.1
python release/desktop.py build 0.6.1
```

`check` refuses to go on when the versions disagree, the version is already
tagged, the checkout has uncommitted changes, or the Bunker pin is not the
tag's commit.

`build` writes to `<work>/<version>` (an empty folder each time):

- `Nier Reincarnation.exe`, linked the way the web builder links it,
- `work/site/windows`, the new browser kit,
- `report.json`: the commit, both versions, every player file that changed,
  was added or removed against the previous release, the link objects that
  changed, and the EXE's SHA-256 and size.

The kit must pass `recompiler/web/check_player.py` (blank emblem placeholder,
windowed launcher) before the EXE is linked.

`build VERSION` uses the [native compiler](../BUILDING.md#without-a-browser)
by default. Set `native` in `machine.json` to the folder containing `tools.json`.
`--native TOOLS` overrides this setting. Without either setting the command
uses `REINCOMP_NATIVE_TOOLS`, then `build-output/native-tools`. A missing
toolchain stops the build. Use `--browser` to opt in to browser compilation.
Only that mode needs the `edge` path in `machine.json`.

`report.json` records the compiler in `exeBuilder`. If a native build stops,
`build VERSION --resume` moves its folder aside (`<version>.stopped-<time>`)
and starts again from an empty one. A browser build cannot resume.

A native build keeps its compiled shards (the lifted game code, about 1.6 GB) in
one folder that every release built on the machine shares: `<work>/native-shards`,
or the folder machine.json names as `shards`. A shard is reused only by a build
with the same native tools, kit plan, semantics and entry lists; each such set has
its own subfolder, named by their SHA-256. When none of them changed, as between
0.6.5 and 0.7.1, the EXE step compiles nothing and takes minutes instead of most of
an hour; the build log says how many shards were reused and compiled. `--check N`
still recompiles N of them with the browser tools and compares. To compile every
shard again, name an empty `shards` folder. Subfolders of older sets are not
removed: delete the ones no release uses any more by hand.

## Machine

`release/machine.json` names the release machine's tools. It stays on that
machine (it is in `.gitignore`); copy `release/machine.example.json` and fill in
the paths. It names the 3.7.1 APK, the
original master, Unity 2019.4.29f1's `win64_nondevelopment_il2cpp` player (with
its PDB), LLVM's `llvm-pdbutil` and `llvm-undname`, MinGW g++, Go 1.25.8, Node
and the native compiler tools. Check each against its published or pinned hash when you set it up.
Run it with Python 3.12 or newer.

## Test, pack and publish

Test the EXE in a game (install it in an empty folder and play to the Portal
Cage) and the Linux runtime, then record what passed. Each record holds the
tested file's SHA-256:

```
python release/desktop.py tested 0.6.1 windows
python release/desktop.py tested 0.6.1 linux
```

The Linux runtime is still built by hand: put its tar in `<work>/<version>/linux/`
and its pin in `<work>/<version>/linux-release.json`.

`pack` runs on the release machine, on the built commit with no changes. It
refuses files that were not tested and writes `<work>/<version>/publish`:

- `runtime/`, the prepared Windows runtime for the private repository,
- `bunker-windows-browser-<bunker>-reincomp-<version>.zip`, the browser kit,
- the Linux tar,
- `release.json`, everything publish needs to know.

It also writes the new pins into `release.lock.json` and `bunker.lock.json`.
For a release with Japanese support, [attach the JP files](#japanese-desktop-files)
after `pack` and before committing. Each pack needs its own tested JP binaries.
Commit them with the changelog's `## <version>` section. Preview the GitHub
release notes with `python release/desktop.py notes <version>`. The command
joins wrapped lines within paragraphs and list items so GitHub can fit the
text to the reader's screen. Publish checks that only the pins and changelog
changed after the build.

`publish` needs git and the GitHub CLI signed in as the owner of the
repositories, so it may run on another machine: copy the publish folder there
and give it with `--files`.

```
python release/desktop.py publish 0.6.1 --files <publish folder>
```

In order, it pushes the runtime to the private repository, pushes `main` and
the tag (the tag's Release workflow builds the launcher and toolchain),
attaches the kit to the Bunker release, attaches the Linux tar once the
reincomp release exists, commits the web builder's pins to Bunker, deploys the
site, and waits until the live site serves the new release. A step that is
already done is skipped, so after a failure fix the cause and run it again.
A release asset of the same name with another digest stops it.

## Japanese desktop files

The JP build uses the same version and Bunker commit as Global. Build
and test the [JP player and Linux runtime](../docs/japanese-desktop.md#building-from-source)
before packaging. Use a Bunker release that contains the desktop JP workers
and site checks. Follow the normal Global process through `desktop.py pack`.
Run the commands below in the re[in]comp checkout. Paths are examples.

1. Set `$kit` to the JP build's `work-jp/site/windows-jp`, `$player` and
   `$tested_sha` to the tested one-file JP player and digest, `$bunker` to the
   matching checkout, and `$linux` to the directory with the JP Linux
   runtime archive and its JSON pin. Choose a new candidate directory.

   ```sh
   python release/jp.py --kit "$kit" --exe "$player" --exe-sha256 "$tested_sha" \
     --linux-release "$linux/linux-jp-release.json" --web "$bunker/web" --out candidate
   ```

2. Stage the normal Bunker site with the Global files plus
   `--windows-jp-kit "$kit" --windows-jp-runtime candidate/runtime`,
   `--linux-jp-release "$linux/linux-jp-release.json"` and
   `--jp-output preview/reincomp --output preview/bunker`. Serve the common
   parent and test both input pairs on both desktop tabs. Use the JP-only
   offline package for release. The combined package (`--regions both`)
   is useful for local tests and exceeds the single release asset limit.

   ```sh
   python build/offline_builder/package.py --regions jp --cache cache --out offline \
     --jp-lock candidate/jp.lock.json --jp-kit candidate/bunker-windows-jp-browser-*.zip \
     --jp-linux-runtime "$linux"/reincomp-linux-jp-x86_64-*.tar.gz --site preview/bunker
   ```

   For an offline build host also supply `--notices` with the pinned notice pack.
   Test both platforms without network access. Compare the combined EXE and
   PAK hash against the tested source EXE. The Linux TAR should include the
   verified runtime in addition to the web build's six files. For local
   RecompLauncher builds use `build/recomplauncher/package.py` with
   `--region jp --jp-lock candidate/jp.lock.json`, the JP `--kit`,
   `--site preview/bunker` and JP `--linux-runtime`.

3. Reconstruct the companion site from the verified offline package and
   attach the JP release files to the local Global pack. Omit `--publish-dir`
   for a check that leaves the source pins untouched.

   ```sh
   python release/jp_pages.py offline/reincomp-builder-jp-*.zip --bunker "$bunker" \
     --jp-lock candidate/jp.lock.json --out staged/reincomp \
     --linux-runtime "$linux"/reincomp-linux-jp-x86_64-*.tar.gz --publish-dir "$publish"
   ```

   The three added assets are the JP browser kit, Linux runtime and JP-only
   offline builder. Keep the player EXE, PAK, game TAR, originals, test
   profiles and resource library private. Restage Bunker with
   `--jp-companion staged/reincomp/desktop-jp.json --output staged/bunker`
   in place of the local JP flags. Serve `staged` to check both sites together.

4. Include the updated `release.lock.json` in the normal release commit.
   For the first deployment configure the re[in]comp repository's Pages
   source for GitHub Actions. The public `publish` stage uploads the JP assets,
   deploys the companion at `/reincomp/` and checks it before enabling the
   Japanese option at `/bunker/`. The two sites must share an origin.

## Still by hand

The in-game tests and the Linux runtime build.
