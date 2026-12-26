<p align="center">
  <img src="docs/images/icon.png" width="128" alt="The Bonfire icon: a fire of dots over two crossed logs">
</p>

# Bonfire

[![CI](https://github.com/guimilreu/Bonfire/actions/workflows/ci.yml/badge.svg)](https://github.com/guimilreu/Bonfire/actions/workflows/ci.yml)
[![License: Apache-2.0](https://img.shields.io/badge/license-Apache--2.0-blue)](LICENSE)

Bonfire is a launcher for playing your Windows games on a Mac. It installs Steam for you, shows your library next to the games you add yourself, and opens each game on its own engine: [Wine](https://www.winehq.org), with Direct3D translated to Metal, tuned for low input delay.

Everything works with a controller, a keyboard, or a mouse.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/images/library-dark.png">
  <img src="docs/images/library-light.png" alt="The Bonfire library: the focused game in a dark panel of dots, with its last session, a Play button, and its cover over a fire. The other games are in a row below">
</picture>

> [!NOTE]
> **This is the first release, and few games have been tested.** If a game does not work, [tell us which one](https://github.com/guimilreu/Bonfire/issues).

**Contents:** [Features](#features) · [Limits](#limits) · [Install](#install) · [Controls](#controls) · [How it works](#how-it-works) · [Input delay](#input-delay) · [Development](#development) · [Contributing](#contributing) · [License](#license)

## Features

- **Your library at a glance.** The focused game in front, with its cover, its playtime, and how its last session went. In light and dark, in a window or in full screen.
- **Steam, set up for you.** Bonfire downloads the official installer, prepares the Windows environment, and keeps Steam in the background so that Play responds at once.
- **Any other game, too.** Add a game from GOG, itch.io, or an old disc: choose its `.exe` or its folder, or drop it on the window. Bonfire finds the program that opens it, takes its name and icon, and runs its installer if it has one. Steam is not needed for these.
- **Settings for each game.** Three latency profiles, a frame rate limit, and a second way of drawing DirectX 8 and 9 games that do not look right, without editing configuration files.
- **MetalFX in games with DLSS.** Turned on for a game, its DLSS option works, and MetalFX does the upscaling. It is off by default, because it only pays in games that are heavy for the graphics chip.
- **Sessions that are measured.** After you play, see the frame rate, the hitches, and how long a finished frame took to reach the screen. In Direct3D 10 and 11 games, Bonfire also says what caused the hitches, and what you can do about it.
- **Effects ready before you play.** The first time a game shows an effect, it has to be built for your Mac, and that is a stall. Bonfire remembers the ones each Direct3D 10 and 11 game used, and builds them again before play when an update threw them away.
- **Video and controllers.** Cutscenes play, and Xbox and PlayStation controllers reach the game, with rumble.
- **An answer when a game fails.** Bonfire looks for known anti-cheats that do not run on Wine, warns you before you play, and suggests what to try when a game does not open.
- **Out of the way while you play.** The launcher stops reading the library and moving anything on the screen while a game is open.
- **The basics, close at hand.** Search by typing, favorites, hidden games, download progress, install, and uninstall.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/images/session-dark.png">
  <img src="docs/images/session-light.png" alt="The last session of a game: its frame rate drawn in dots, with the hitches in orange, under the title 9 of 14 hitches came from new effects">
</picture>

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/images/settings-dark.png">
  <img src="docs/images/settings-light.png" alt="The settings of a game: latency and frame rate limit, each with its options side by side">
</picture>

## Limits

- **Anti-cheat:** games that need EasyAntiCheat, BattlEye, or EA AntiCheat probably won't open.
- **Direct3D 12:** experimental. Games that ask for feature level 12_0 or higher, mesh shaders, or ray tracing do not open.
- **Direct3D 8 and 9:** the default is the fastest way, but its first use of each effect stalls the game for longer. **Safe**, in the settings of the game, is slower and stalls less.
- **Stores:** only Steam has its library read. Games from other stores are added one by one, and those that need their store's own launcher have not been tested.
- **Old games:** programs for DOS and for 16-bit Windows do not open.

## Install

You need a Mac with Apple silicon and macOS 15 or newer.

### Ready-made app

1. Install Rosetta, if you do not have it yet: open Terminal and run `softwareupdate --install-rosetta`.
2. Download `Bonfire.zip` from [Releases](https://github.com/guimilreu/Bonfire/releases) and drag the app to your Applications folder.
3. Open the app. It isn't signed with a paid Apple certificate, so macOS blocks it the first time. Go to **System Settings → Privacy & Security** and click **Open Anyway**.
4. Choose **Install Steam**, and sign in to your account in the Steam window. Your library appears by itself. To play without Steam, choose **Add a game** instead.

### Build it yourself

You also need Xcode 26 with its Metal toolchain, and these:

```sh
xcodebuild -downloadComponent MetalToolchain
brew install bison cmake glslang meson mingw-w64 ninja pkgconf
```

Then build the engine and install the app:

```sh
git clone https://github.com/guimilreu/Bonfire.git
cd Bonfire
runtime/scripts/build-all.sh
app/install.sh
```

`build-all.sh` compiles LLVM, Wine, and everything else in the engine, so it takes an hour or more and several gigabytes of disk. The engine itself is about 580 MB. You only need it again when the engine changes. `install.sh` puts `Bonfire.app` in `/Applications` with the engine inside.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/images/setup-dark.png">
  <img src="docs/images/setup-light.png" alt="The first screen, with a big fire of dots, the text Play your Windows games, and two buttons: Install Steam and Add a game">
</picture>

## Controls

| Action | Keyboard | Controller |
|---|---|---|
| Navigate | Arrow keys | D-pad or left stick |
| Play, or confirm | Return | A |
| Go back | Esc | B |
| Game settings | From the buttons of the game | X |
| Add to favorites | From the buttons of the game | Y |
| Jump along the shelf | | LB and RB |
| Bonfire settings | ⌘ , | Menu |
| Add a game | ⌘ O | |
| Search | Type, or ⌘ F | |
| Refresh the library | ⌘ R | |

Games see a DualShock 4 or a DualSense as an Xbox controller, which is what most of them expect. For the ones made for it, turn on **Native PlayStation controller** in the settings of Bonfire.

## How it works

```mermaid
flowchart LR
  App[Bonfire] -->|reads the library from disk| Steam[Steam for Windows]
  App -->|asks to play| Steam
  Steam --> Game[Game]
  App -->|opens the games you added| Game
  Game -->|Windows calls| Wine
  Game -->|Direct3D 10 to 12| DXMT
  Game -->|Direct3D 8 and 9| DXVK
  DXVK -->|Vulkan| MoltenVK
  DXMT --> Metal
  MoltenVK --> Metal
  DXMT -->|frame times| App
```

| Part | Choice | Reason |
|---|---|---|
| App | Swift and SwiftUI | Native, with no dependencies |
| Windows | Wine 11, x86-64 under Rosetta | Runs 32-bit and 64-bit games |
| Direct3D 10 to 12 | [DXMT](https://github.com/3Shain/dxmt) | Goes from Direct3D to Metal directly |
| Direct3D 8 and 9 | [DXVK-Sarek](https://github.com/pythonlover02/dxvk-sarek) on [MoltenVK](https://github.com/KhronosGroup/MoltenVK) | Faster than the renderer of Wine, which stays as **Safe** |
| Video | GStreamer and FFmpeg | What Wine plays video through, without the parts under the GPL |
| Controllers | SDL | Shows every controller to the game as one it knows |
| Library | The files that Steam keeps on disk | No API key, and no password in Bonfire: you sign in to Steam itself |
| Games you add | One list of paths, in `games.json` | The files stay where they are, and removing a game from the library does not delete them |

Bonfire sends no usage data. Its settings, measurements, and Windows environment stay in `~/Library/Application Support/Bonfire`.

The changes to Wine, DXMT, and DXVK are patches in [`runtime/patches`](runtime/patches), applied to pinned versions during the build. The ones that matter most:

- **msync:** the threads of a game wait for each other through shared memory and Mach, instead of asking the Wine server every time. Set `WINEMSYNC=0` to turn it off.
- **Waits that end on time:** a game that asked to sleep for 16 ms woke up about 3 ms late. Now it is a few hundredths of a millisecond.
- **Every movement of the mouse:** macOS joins them, and Wine passed on about 60 per second. Now they arrive as they happen, and are only joined when the game reads them less often than that.
- **32-bit programs:** they no longer crash at random when they start under Rosetta.
- **Direct3D 12:** more of it, with tests in [`lab/dx12-tests`](lab/dx12-tests).

## Input delay

A finished frame that waits in a queue is a frame with old input in it. The default profile keeps that queue at one frame, and holds the game until the screen can take the next one, so that it reads your input as late as possible.

| Profile | Frame queue | Waits for the screen | When to use it |
|---|---|---|---|
| **Lowest** (default) | 1 | Yes | Most games |
| **Balanced** | 2 | No | Heavy games that drop frames on Lowest |
| **Compatible** | 3 | No | Games that freeze or flicker on the others |

On an Apple M5, our Direct3D 11 test program running at 100 fps took a median of 19 ms from handing over a frame to that frame appearing on the screen. That is a simple scene, not a game: the numbers of your games are in the launcher after each session.

## Development

The app looks for the engine in `runtime/dist` when it runs from the checkout. Set `BONFIRE_ENGINE` to use another one, and `BONFIRE_HOME` to keep settings and Windows environments in another folder.

| Command | What it does |
|---|---|
| `swift run BonfireApp` | Runs the launcher |
| `swift run bonfire library` | Lists the games of the account and the ones you added |
| `swift run bonfire add <game.exe or folder>` | Adds a game to the library, with the launch arguments that follow it |
| `swift run bonfire play <id>` | Plays a game of the library |
| `swift run bonfire run <game.exe>` | Runs any Windows executable, without Steam |
| `swift run bonfire session` | Prints the measurements of the last session |
| `app/bundle.sh` | Builds `.build/Bonfire.app`, without the engine |
| `app/package.sh <version>` | Writes the files of a release in `build/` |
| `swift test` | Runs the tests, which draw every screen with an invented library |
| `SNAPSHOTS=<folder> swift test` | Also saves the screens, which are the images on this page |
| `swift scripts/make-icon.swift app/AppIcon.icns` | Draws the app icon |

| Path | Contents |
|---|---|
| [`app`](app) | The launcher, its icon, and its install script |
| [`kit`](kit) | BonfireKit: the engine, prefixes, Steam, and measurements |
| [`cli`](cli) | The `bonfire` command |
| [`runtime`](runtime) | Build scripts and patches for the engine |
| [`lab`](lab) | Test programs for Direct3D, Vulkan, video, controllers, input, and thread synchronization, and the frame time report |
| [`tests`](tests) | Tests of the library, the settings, and the screens |

## Contributing

- **A game that works, or does not:** open an [issue](https://github.com/guimilreu/Bonfire/issues) with the game, your Mac, your macOS version, and the latency profile. This is what helps most now.
- **Code:** open an issue before anything larger than a small fix, so nobody works on something that is about to change.

Contributions are accepted under the license of the part they change.

## License

Bonfire is [Apache-2.0](LICENSE). The patches in `runtime/patches` follow the license of what they change: the LGPL 2.1 or later for Wine and DXMT, and the zlib license for DXVK. The build also downloads and compiles GStreamer and FFmpeg (LGPL 2.1 or later), GnuTLS and its libraries (LGPL), MoltenVK (Apache-2.0), SDL (zlib), and FreeType (FreeType License). The app carries their licenses in `Contents/Resources/engine/licenses`, and each release comes with the sources of the parts under the LGPL. msync was written by Marc-Aurel Zent on top of esync, by Zebediah Figura; our patch starts from the CrossOver version ported to Wine 11 in [mcsoda](https://github.com/koels-net/mcsoda).

Bonfire is an independent project, not affiliated with Valve, Apple, CodeWeavers, or the Wine project. Steam is a trademark of Valve Corporation.
