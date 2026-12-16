# re[in]comp

Play **NieR Re[in]carnation** on **Windows or Linux** with a mouse, keyboard or controller. The game runs natively on x86-64 using the desktop Unity player and [Bunker](https://github.com/veritr1x/bunker) for offline play.

**[Build the game](https://veritr1x.github.io/bunker/)** · <a name="build-offline-without-the-web-builders-site"></a>[Offline builder](docs/setup.md#offline-builder) · [What's new](CHANGELOG.md)

## How to play

You'll need your own **original 3.7.1 ARM64 APK**, its matching master data and the Android resource dump (`.7z` or `.zip`). The builder checks the files locally in your browser.

| Edition | APK package ending | Master data |
| --- | --- | --- |
| Global | `nierspww` | `20240404193219.bin.e` |
| [Japanese](docs/japanese-desktop.md) | `nierspjp` | `20240405123139.bin.e` |

1. In the [builder](https://veritr1x.github.io/bunker/), choose **Windows** or **Linux**, select the APK and master data, then click **Build**.
2. **[Windows](docs/windows-web-builder.md)** — Save both the EXE and PAK in the same writable folder. Run the EXE.<br>
   <a name="play-the-tar-on-linux"></a>**[Linux](docs/linux-web-builder.md)** — Extract the TAR and run `./Play.sh` in the extracted folder. The first launch downloads and verifies the runtime.
3. In Bunker, choose your Android resource dump and select **Deploy**. After setup, you can play offline.

Keep Global and Japanese builds in separate folders. Each has its own saves and settings.

<a name="controls"></a>
<a name="real-time-battles"></a>

## During play

**Ctrl+B** opens Bunker. **Esc** goes back. **Alt+Enter** toggles fullscreen.

- [Controls and free camera](docs/playing.md#controls) · [Real-time battles](docs/real-time-combat.md) · [Display and HDR](docs/playing.md#display)
- [Build your first mod](docs/build-a-mod.md) · [Install and manage mods](docs/external-mods.md) · [One ZIP for desktop and mobile](docs/portable-mods.md) · [Make a walkable picturebook](docs/picturebooks.md)
- <a name="saves"></a>[Back up or import a save](docs/playing.md#saves) · [Play on multiple devices](https://github.com/veritr1x/bunker/blob/main/docs/REMOTE.md)

<a name="restoring-bunker-on-windows"></a>
<a name="server-ports"></a>

## Setup and help

<a name="play-with-recomplauncher"></a>[RecompLauncher](docs/setup.md#recomplauncher) · [Steam Deck and Proton](docs/proton.md) · [Windows launcher recovery](docs/setup.md#restoring-bunker-on-windows) · [Server ports](docs/setup.md#server-ports) · [Known issues](docs/playing.md#known-issues)

[Build from source](BUILDING.md) · [Releases](https://github.com/veritr1x/reincomp/releases/latest) · [Credits](docs/playing.md#credits) · [MIT license](LICENSE)

Unofficial hobby project built with extensive AI assistance from OpenAI Codex and Anthropic Claude. NieR Re[in]carnation is by SQUARE ENIX and Applibot.
