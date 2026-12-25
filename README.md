<p align="center">
  <img src="docs/images/icon.png" width="128" alt="The Bonfire icon: a flame inside a dark rounded square">
</p>

# Bonfire

[![CI](https://github.com/guimilreu/Bonfire/actions/workflows/ci.yml/badge.svg)](https://github.com/guimilreu/Bonfire/actions/workflows/ci.yml)
[![License: Apache-2.0](https://img.shields.io/badge/license-Apache--2.0-blue)](LICENSE)

Bonfire is a launcher for playing your Windows Steam games on a Mac. It installs Steam for you, shows your library in full screen, and opens each game on its own build of Wine and [DXMT](https://github.com/3Shain/dxmt), which translates Direct3D to Metal, tuned for low input delay.

It is made to be used from the couch: everything works with a controller, a keyboard, or a mouse.

> [!WARNING]
> **Bonfire is on its way to 1.0.0, and has no release yet.** To try it today you build it from source, engine included. Much will change before the first release, and few games have been tested.

**Contents:** [Features](#features) · [Limits](#limits) · [Build it](#build-it) · [Controls](#controls) · [How it works](#how-it-works) · [Input delay](#input-delay) · [Development](#development) · [Contributing](#contributing) · [License](#license)

## Features

- **Your library in full screen.** The art of the focused game fills the screen, with its name, playtime, and last session on top.
- **Steam, set up for you.** Bonfire downloads the official installer, prepares the Windows environment, and keeps Steam in the background so that Play responds at once.
- **Settings for each game.** Choose between three latency profiles and a frame rate limit, without editing configuration files.
- **Sessions that are measured.** After you play, see the frame rate, the hitches, and how long a finished frame took to reach the screen.
- **An answer when a game fails.** Bonfire looks for known anti-cheats that do not run on Wine, warns you before you play, and suggests what to try when a game does not open.
- **The basics, close at hand.** Search by typing, favorites, hidden games, download progress, install, and uninstall.

## Limits

- **Anti-cheat:** games that need EasyAntiCheat, BattlEye, or EA AntiCheat probably won't open.
- **Direct3D:** the focus is Direct3D 11. Direct3D 12 is experimental, and the latency profiles do not cover it.
- **Stores:** only Steam.

## Build it

You need a Mac with Apple silicon, macOS 15 or newer, Rosetta, and Xcode 26 with its Metal toolchain.

```sh
softwareupdate --install-rosetta
xcodebuild -downloadComponent MetalToolchain
brew install bison cmake meson mingw-w64 ninja pkgconf
```

Then build the engine and install the app:

```sh
git clone https://github.com/guimilreu/Bonfire.git
cd Bonfire
runtime/scripts/build-all.sh
app/install.sh
```

`build-all.sh` compiles LLVM, Wine, and DXMT, so it takes a while and several gigabytes of disk. You only need it again when the engine changes. `install.sh` puts `Bonfire.app` in `/Applications` with the engine inside.

Open Bonfire, choose **Install Steam**, and sign in to your account in the Steam window. Your library appears by itself.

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
| Search | Type, or ⌘ F | |
| Refresh the library | ⌘ R | |

## How it works

```mermaid
flowchart LR
  App[Bonfire] -->|reads the library from disk| Steam[Steam for Windows]
  App -->|asks to play| Steam
  Steam --> Game[Game]
  Game -->|Windows calls| Wine
  Game -->|Direct3D| DXMT
  DXMT --> Metal
  DXMT -->|frame times| App
```

| Part | Choice | Reason |
|---|---|---|
| App | Swift and SwiftUI | Native, with no dependencies |
| Windows | Wine 11, x86-64 under Rosetta | Runs 32-bit and 64-bit games |
| Graphics | DXMT | Goes from Direct3D to Metal directly |
| Library | The files that Steam keeps on disk | No API key, and no password in Bonfire: you sign in to Steam itself |

Bonfire sends no usage data. Its settings, measurements, and Windows environment stay in `~/Library/Application Support/Bonfire`.

The changes to Wine and DXMT are small patches in [`runtime/patches`](runtime/patches), applied to pinned versions during the build.

## Input delay

A finished frame that waits in a queue is a frame with old input in it. The default profile keeps that queue at one frame, and holds the game until the screen can take the next one, so that it reads your input as late as possible.

| Profile | Frame queue | Waits for the screen | When to use it |
|---|---|---|---|
| **Lowest** (default) | 1 | Yes | Most games |
| **Balanced** | 2 | No | Heavy games that drop frames on Lowest |
| **Compatible** | 3 | No | Games that freeze or flicker on the others |

On an Apple M5, our Direct3D 11 test program running at 100 fps took a median of 19 ms from handing over a frame to that frame appearing on the screen. That is a simple scene, not a game: the numbers of your games are in the launcher after each session.

## Development

The app looks for the engine in `runtime/dist` when it runs from the checkout. Set `BONFIRE_ENGINE` to use another one.

| Command | What it does |
|---|---|
| `swift run BonfireApp` | Runs the launcher |
| `swift run bonfire library` | Lists the games of the account |
| `swift run bonfire run <game.exe>` | Runs any Windows executable, without Steam |
| `swift run bonfire session` | Prints the measurements of the last session |
| `app/bundle.sh` | Builds `.build/Bonfire.app` |

| Path | Contents |
|---|---|
| [`app`](app) | The launcher, its icon, and its install script |
| [`kit`](kit) | BonfireKit: the engine, prefixes, Steam, and measurements |
| [`cli`](cli) | The `bonfire` command |
| [`runtime`](runtime) | Build scripts and patches for Wine and DXMT |
| [`lab`](lab) | Direct3D test programs and the frame time report |

## Contributing

- **A game that works, or does not:** open an [issue](https://github.com/guimilreu/Bonfire/issues) with the game, your Mac, your macOS version, and the latency profile. This is what helps most now.
- **Code:** open an issue before anything larger than a small fix, so nobody works on something that is about to change.

Contributions are accepted under the license of the part they change.

## License

Bonfire is [Apache-2.0](LICENSE). The patches in `runtime/patches` change Wine and DXMT, and follow their license, the LGPL 2.1 or later.

Bonfire is an independent project, not affiliated with Valve, Apple, CodeWeavers, or the Wine project. Steam is a trademark of Valve Corporation.
