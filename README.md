# Keystack

Keystack is a launcher for macOS, with builds for Linux and Windows, written in [Blood](https://github.com/anomalyco/blood). Press a key to open apps, find files, search your clipboard, manage windows and get quick answers.

Keystack is made from Anomaly’s [Switchblade](https://github.com/anomalyco/switchblade) (MIT). It is a separate project, not connected with Anomaly.

![The Keystack launcher with pinned and suggested apps](docs/images/launcher.png)

![The Extensions page of the Keystack settings window on macOS](docs/images/settings.jpg)

Both pictures show made-up demo data.

## What it does

- **Search:** apps, files, bookmarks, settings and commands.
- **Answers:** type `20% off 150`, `72 F to C` or `3pm pst in est` and press Return to copy the result.
- **Clipboard history:** text, links, images and files, searchable and kept in files only your account can read. Copies from password managers are skipped. Encryption of the history is a setting.
- **Snippets and Quicklinks:** saved texts and links with placeholders. Snippets can expand as you type on macOS and Windows; this is off until you turn it on.
- **Windows:** snap, move and resize windows, switch between them, and save layouts. On Linux this needs X11, Hyprland or sway.
- **Ports and Activity:** see which program uses a port, and stop it after a question.
- **Storage and Uninstall** (macOS): see what fills the disk, and remove apps with the files they leave behind.
- **Ask AI:** talk to an agent you have installed: OpenCode, Claude Code, Codex or Pi.
- **Everyday tools:** notes, timers and alarms, emoji, translation, dictionary, weather, calendar, audio devices and a color picker.
- **Extensions:** a few lines of text, TypeScript, or WebAssembly written in Blood. Each one lists what it may use, and its code runs only after you approve it.
- **Command line:** `keystack <command>` controls the launcher, and `keystack mcp` connects an agent.

Most parts can be switched off in Settings, Extensions. Weather, exchange rates, translation and link previews ask public services on the internet.

> [!WARNING]
> Uninstall normally moves apps to the Trash, but Homebrew removals are permanent. The optional Deep Clean runs Homebrew’s `--zap`, which can also delete data that isn’t on the list you reviewed.

## What is not ready

- **The Mac download is an early test version.** Apple has not checked it, so macOS stops it the first time. [Read this first](docs/ALPHA.md) shows what to click. It does not update itself. Linux and Windows have no download.
- **Linux is less tested.** In the last full run (1 January 2027, arm64 in a virtual machine) all 6,466 tests passed. The x86_64 app was built and its C tests passed.
- **Windows is less tested.** The last run (1 January 2027) ended early: of 2,711 tests 13 failed. The causes were repaired, but there has been no full run since.
- **Old names remain.** The profile folder `~/.switchblade-studio`, the links `switchblade-studio://`, the file name `switchblade.toml` and the variables `SWITCHBLADE_*` keep the names of earlier versions.

## Download

For Macs with an Apple chip and macOS 15 or newer: the newest zip is on the [releases page](https://github.com/FasalZein/keystack/releases).

## Build

```sh
git clone https://github.com/FasalZein/keystack
cd keystack
```

**macOS 15 or newer**, Apple silicon, with Xcode:

```sh
./scripts/install-toolchain.sh macos-arm64      # the pinned Blood compiler, into .toolchain/
./scripts/build.sh --release --unsigned
open .build/Keystack.app
```

Without a signature, macOS may ask for its permissions again after each build. To avoid that, run `./scripts/bootstrap.sh` once: it adds a self-signed certificate to your login keychain. Then build without `--unsigned`.

**Linux x86_64**, glibc 2.38 or newer, with Clang, [wgpu-native](https://github.com/gfx-rs/wgpu-native) and the packages that the [Linux check](.github/workflows/linux.yml) installs:

```sh
./scripts/install-toolchain.sh linux-x86_64
WGPU_NATIVE_PREFIX=/usr/local ./scripts/build-linux.sh   # the folder that holds include/ and lib/ of wgpu-native
.build/switchblade --background
```

The launcher opens with `Alt+Space` on X11, and on Wayland where the GlobalShortcuts portal assigns keys. Elsewhere, for example on Hyprland, bind a key to `.build/switchblade --toggle`.

**Windows 11 x64**, from Git Bash with LLVM, the MSVC Build Tools and the Windows SDK:

```sh
./scripts/install-toolchain.sh windows-x86_64
./scripts/build-windows.sh                      # builds .build/win/keystack.exe
```

[Keystack on macOS](docs/STUDIO.md) has the details of first use. To look at the app without touching your data, add `--demo`.

## An extension in a few lines

On macOS the program is `.build/Keystack.app/Contents/MacOS/keystack`. This makes a command that searches the Rust packages on crates.io:

```sh
keystack ext create crates --template recipe
keystack ext test ./crates       # runs it against a saved answer, without a network
keystack ext install ./crates
keystack ext approve crates      # shows what it may use, and asks
```

The whole extension is a short description, `switchblade.toml`, and this `recipe.txt`:

```text
[search]
fetch https://crates.io/api/v1/crates?per_page=20&q={typed}
each crates
  row {name}
  beside {description}
  note {downloads|short}
  open https://crates.io/crates/{name}
  copy cargo add {name}
end
nothing No crate is called that
```

[An extension in ten lines](docs/RECIPES.md) explains each word.

## Docs

- Use: [Keystack on macOS](docs/STUDIO.md) · [settings in a file](docs/settings-file.md) · [moving from Raycast or Alfred](docs/MIGRATING-FROM-RAYCAST.md) · [syncing your settings](docs/SYNC.md) · [deep links](docs/DEEP-LINKS.md) · [themes](docs/THEMES.md)
- Extend: [recipes](docs/RECIPES.md) · [writing extensions](docs/EXTENSION-AUTHORING.md) · [extension files](docs/EXTENSIONS.md) · [WebAssembly plugins](docs/PLUGINS.md) · [changing parts of the app](docs/CHANGE_THIS.md)
- Agents: [controlling Keystack from a program](docs/AGENT-SKILL.md)
- Code: [architecture](docs/ARCHITECTURE.md) · [working on the app](docs/hot-reload.md) · [updating Blood](docs/blood-update.md)

Found a problem or missing something? [Open an issue](https://github.com/FasalZein/keystack/issues).

## Licenses

Keystack is under the [MIT license](LICENSE): copyright Anomaly for Switchblade, and Fasal Zein for the changes.

- Icons based on [Solar](https://www.figma.com/community/file/1166831539721848736) by 480 Design, [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/). Changed: shapes, colours, gradients, tiles and sizes. The palette icon uses an outline from [pi-roam-arc](https://github.com/FasalZein/pi-roam-arc) (MIT). [Both notices](assets/ember/LICENSE).
- Several parts are based on [Bloodcast](https://github.com/ChloeVPin/Bloodcast) (MIT). [Notice](libs/ui/mac/LICENSE.control-glass).
- The WebAssembly runtime and the JavaScript engine are vendored: [bwasm](libs/bwasm/LICENSE), [psychoscript](libs/psychoscript/core/LICENSE).
