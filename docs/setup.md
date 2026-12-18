# Desktop setup

[Web builder](https://veritr1x.github.io/bunker/) · [Japanese edition](japanese-desktop.md) · [Offline builder](#offline-builder) · [RecompLauncher](#recomplauncher) · [Server ports](#server-ports)

Use the [original APK and master data for your edition](../README.md#how-to-play). The resource dump for both desktop systems is the Android archive. Keep each installation in a separate folder.

## Windows

Save the EXE and PAK together in a writable folder, then start the EXE. Select the Android resource dump and choose **Deploy**.
For details on asset storage and first launch, see [Windows setup](windows-web-builder.md).

If you see a plain **Bunker setup** window with **Choose resource archive**
and **Copy extracted folder**, WebView2 couldn't start. You can still install
the game files and select **Deploy**. The in-game Bunker needs WebView2.
See [Restoring Bunker on Windows](#restoring-bunker-on-windows).

For Proton on Linux or Steam Deck, add the Windows download `NierReincarnation.exe` to Steam
as a non-Steam game and select Proton under **Properties → Compatibility**.
Keep the shortcut pointed at that same EXE after selecting **Deploy**.
See the [Proton gameplay checks](proton.md) for the tested setup and how
to verify keyboard movement in a field or storybook scene.

## Linux

On x86-64 Linux, choose **Linux** in [Bunker's web builder](https://veritr1x.github.io/bunker/)
and select a matching APK and master pair from the [edition table](../README.md#how-to-play). The TAR
includes the game files prepared from those inputs. The example below uses
Global. [JP has its own archive and install folder](japanese-desktop.md#linux).

Save `NieR-Reincarnation-Linux-x86_64.tar` and your resource dump
`resource_dump_android.7z` in your Downloads folder. Open a terminal and run
these commands for the first launch.

```sh
cd "$HOME/Downloads"
tar -xf NieR-Reincarnation-Linux-x86_64.tar
cd "NieR Reincarnation"
./Play.sh
```

The first launch downloads and verifies the runtime. On a Linux desktop,
Bunker opens in a window. Click **Choose** to select the resource archive or
an imported folder containing `assets/revisions`, then **Deploy**.
To launch directly from a terminal, use `./Play.sh --dump "/path/to/archive"`
or `./Play.sh --assets "/path/to/library"`.

To play again, run these two commands.

```sh
cd "$HOME/Downloads/NieR Reincarnation"
./Play.sh
```

For offline setup and system requirements, see [Native Linux setup](linux-web-builder.md).

## Offline builder

Download the [release](https://github.com/veritr1x/reincomp/releases/latest)
that matches your files. Choose `reincomp-builder-<version>.zip` for Global
or `reincomp-builder-jp-<version>.zip` for Japanese.

1. Extract the ZIP and open `reincomp-builder.exe` on Windows or `./reincomp-builder` on Linux.
2. Select your APK and master data in the local browser window.
3. Open the `output` folder. Windows builds have an EXE and PAK. The Linux TAR includes its runtime for offline setup.

The builder checks its own files before use. You can also run it without
opening a window when Edge, Chrome or Chromium is installed.

```sh
./reincomp-builder --apk game.apk --master 20240404193219.bin.e --platform windows --out output
```

Use `--platform linux` for Linux. For [Japanese builds](japanese-desktop.md#offline-builder-and-recomplauncher),
use `--master 20240405123139.bin.e` with the Japanese APK.
Android and iOS use the [web builder](https://veritr1x.github.io/bunker/).

## RecompLauncher

Choose the [release archive](https://github.com/veritr1x/reincomp/releases/latest)
that matches your original 3.7.1 ARM64 APK. The toolchain ZIP contains developer tools.

| APK | Windows x64 | Linux x64 | Original master data |
| --- | --- | --- | --- |
| Global | `reincomp-<version>-windows-x64.zip` | `reincomp-<version>-linux-x64.tar.gz` | `20240404193219.bin.e` |
| Japanese (JP) | `reincomp-jp-<version>-windows-x64.zip` | `reincomp-jp-<version>-linux-x64.tar.gz` | `20240405123139.bin.e` |

1. Extract each edition into its own writable folder. Linux requires the libraries listed in
   [Native Linux setup](linux-web-builder.md).
2. In RecompLauncher, enable developer tools under **Settings → Developers**.
   Choose **Add a build** and select the extracted folder containing `recomplauncher.json`.
3. In **Easy Setup**, check the edition on the APK and master data prompts.
   Select the matching files and your Android resource dump (7z or ZIP).
   Once setup finishes, select **Play**.

If Easy Setup asks for the other edition, add the matching archive using the steps above.
Keep your existing installation and saves. Older builds shared the **Used last time**
selections between editions. You may need to select the APK and master data once more
for each edition. Both can use the same Android resource dump.

Setup runs locally. RecompLauncher can back up and restore the Bunker save.
Its game settings include frame rate and sound on Windows and window mode on Linux.
On Linux, choose **On launch → Open Bunker** to use the graphical setup window.

## Restoring Bunker on Windows

Select **WebView2 help** in the plain setup window to see the error code.
If the runtime is missing, the player offers to run Microsoft's bundled
Evergreen installer. It downloads WebView2 over the internet after you
agree. Select **Retry** once it finishes, or press **Ctrl+B** again in the
game. On older builds, install the [Evergreen Bootstrapper from Microsoft](https://developer.microsoft.com/microsoft-edge/webview2/#download)
and restart the game. Your game files and save stay in place.

For offline use, close the game and extract **reincomp-webview2-x64.zip**
beside the game's EXE on a local drive. Run **Open Bunker.cmd** to use the
included runtime for this launch. Normal launches try the system runtime
first and can fall back to the adjacent **WebView2** folder.

If setup still looks plain, use
**Export logs** in that window, or close the game and run the following
in PowerShell from the EXE's folder, adjusting the EXE name as needed.

```powershell
& ".\NierReincarnation.exe" -export-logs reincomp-logs.zip
```

On older versions without this option, try opening Bunker once, close the
game and collect `.bunker-player\game\runtime.log` and `.bunker-player\data\game.log`.
For a folder install, look in `game` and `data` beside the EXE. Avoid sharing
`bunker-view.json`, which contains a session token.

## Server ports

The launcher moves the local game, asset and account ports together. Select
an asset port from 8080 to 65535. For example, 11945 uses game port 11868 and
account port 6865. Saved changes apply the next time Lunar Tear starts.

- **Windows and Proton** — Open **Bunker → Options → Modify server**, enter the asset
  port and select **Save**. During play, Ctrl+B opens Bunker. In the native
  setup window used without WebView2, enter the asset port and click **Save ports**.
  To return to port 38080, select **Defaults** (**Restore defaults** in the
  native setup window) and save. The launcher
  stores the choice in `data/launcher.json` inside the player installation.
  If a conflict prevents startup, run `"NierReincarnation.exe" -launcher`
  to open the settings before starting the server.
- **Native Linux** — Open **Bunker → Options → Modify server**. From the terminal,
  run `./Play.sh --server-ports` or `./Play.sh --server-ports 11945`.
  The choice is saved in `.reincomp/server-ports.json` beside `Play.sh`.
  `./Play.sh --server-ports default` restores asset port 8080.
- **RecompLauncher** — Open the game's settings and choose **Server ports →
  Asset port**. This uses the same saved value as the platform launcher.
- **Bunker for Android and iOS** — In the web builder, choose the mobile
  platform, then **03 Build → Experimental :: Port offset**. Enter the asset
  port minus 8080 (3865 for asset port 11945). The generated APK or IPA uses
  that value. Changing ports on an installed mobile copy requires rebuilding
  the package. The Apple-silicon Mac build uses the same IPA.
- **Play on another computer's server** — Open **Bunker → Options → Modify server**,
  choose **Another computer**, enter that computer's name or IP address as the
  **Server host** and select **Save**. **Check** says whether a Bunker server
  answers there on the ports shown, before you save. The launcher then starts
  no server and needs no game files. If the server cannot be reached, the
  launcher opens with the reason. After a change during play, close the game
  and start it again. Choose **This computer** to play on this computer again.
  Nothing is encrypted, so use your own network or a VPN.
- **Serve other devices** — Run `"Nier Reincarnation.exe" -server` or
  `./Play.sh --server`. It serves this installation's save and game files on
  every network this computer is on, at asset port 8080, without starting the
  game, shows this computer's name and address, and runs until it is closed.
  `-server=ADDRESS:PORT` (`--server ADDRESS:PORT`) opens it on one of this
  computer's addresses or another port; either part can be left out. Starting the game on the same computer without the `-server`
  flag will connect to the running server. [Bunker's server guide](https://github.com/veritr1x/bunker/blob/main/docs/REMOTE.md) covers
  the phones and tablets.
