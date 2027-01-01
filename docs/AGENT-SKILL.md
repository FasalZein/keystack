---
name: keystack
description: "Control the Keystack launcher from the CLI or MCP: inspect state, search, run commands, manage settings, quicklinks, snippets, imports, extensions, and GIFs."
---

# Keystack

Keystack is a native launcher for macOS, Windows, and Linux with a built-in local control CLI (`keystack <command>`) and stdio MCP server (`keystack mcp`).

On macOS, the binary lives at `/Applications/Keystack.app/Contents/MacOS/keystack` unless linked onto `PATH`. On Linux and Windows, invoke `keystack` (or `keystack.exe`).

## Launch and toggle

```sh
keystack --background        # start hidden; summon with the global hotkey
keystack --toggle            # show or toggle the running panel (or start visible)
keystack --show              # show the running panel (or start visible)
keystack --doctor            # Linux: platform, icon, and catalog diagnostics
```

On Linux, the built-in Summon Hotkey defaults to `Alt+Space` using X11 or the Wayland `GlobalShortcuts` portal. On Wayland compositors without that portal, bind a compositor shortcut to `keystack --toggle`.

## Control CLI

Control subcommands run directly as `keystack <command>` and print one JSON line: `{"ok":true,"data":...}` (exit `0`) or `{"ok":false,"error":"..."}` (exit `1`). Invalid CLI arguments exit `2`. `keystack ctl <command>` remains accepted as an alias; `ctl` is only required for raw JSON requests (`keystack ctl '{...}'`) and full control CLI help (`keystack ctl --help`).

Pass `--socket PATH` before the subcommand (or set `SWITCHBLADE_CONTROL_SOCK`) to target a specific instance. Without `--socket`, `status`, `search` (commands, quicklinks, snippets, inline answers), `commands`, `config`, `quicklinks`, `snippets`, `import`, `ai-model`, `opencode-url`, `opencode-password`, and `active-tab` fall back to offline execution when Keystack is not running.

### Read state

```sh
keystack status                      # version, running, visible, mode, summon_hotkey, summon_hotkey_bound, counts
keystack search "safari"             # ranked Root results as JSON (does not act)
keystack commands                    # view, built-in command, and Settings tab IDs
keystack inspect [--mode MODE]       # semantic UI tree, rects, and layout audit
keystack screenshot out.png          # offscreen 1500x920 PNG (no focus theft)
keystack logs --limit 50             # recent in-memory diagnostic logs (--clear to reset)
keystack active-tab                  # active macOS browser tab URL, title, and browser
keystack quicklinks list
keystack snippets list               # live requires --allow-private or --demo
```

### Drive the launcher

`mode`, `run`, and `toast` are silent when the panel is hidden; pass `--reveal` to show it. `run` matches exact `cmd:` and `ext:` keys (or falls back to the top search match).

```sh
keystack show                        # also: hide, quit
keystack mode clipboard --reveal     # switch view (see `keystack commands` for names)
keystack run "cmd:window_left_half"
keystack open "switchblade-studio://mode/settings?tab=hotkeys"
keystack toast "Done" [--reveal]
keystack ctl '{"op":"status"}'       # raw JSON control request (requires ctl)
```

### Quicklinks, snippets, and import

```sh
keystack quicklinks add <keyword> <url> [--name N] [--symbol S] [--app A]
keystack quicklinks remove <keyword>
keystack quicklinks save-tab [--keyword K] [--name N]
keystack snippets add <keyword> <name> <content>
keystack snippets remove <keyword>
keystack import <path> [--format FMT] [--dry-run]
```

Include `{query}` in a quicklink URL to make it searchable. `import` formats: `auto`, `raycast`, `alfred`, `espanso`, `csv`, `macos-plist`, `textexpander`, `json`.

## Settings (`keystack config`)

Applies immediately when running, or writes atomically under an advisory lock when offline. Never prints secrets.

```sh
keystack config list [--json]
keystack config get <key> [--json]
keystack config set <key> <value>   # lists accept comma-separated text or a JSON array
keystack config reset <key>
keystack config reset --all
```

Key settings (run `config list` for every key, type, default, allowed values, and platform):

- `summon_hotkey` (all platforms): `auto`, `cmd+space`, `opt+space`, `alt+space`, `ctrl+space`, `super+space`, or a custom chord like `cmd+shift+space`. On Linux, uses X11 or the Wayland `GlobalShortcuts` portal; otherwise bind `keystack --toggle` in your compositor.
- `hotkey_toggle_visibility` (macOS, default `false`): hide the frontmost app when pressing its global hotkey again.
- `hyperkey.enabled`, `hyperkey.key`, `hyperkey.shift`, `hyperkey.quick_press` (macOS, Windows; `summon` quick press is macOS-only).
- `cmd_tab_switcher`, `snippets.auto_expand`, `launch_at_login`, `menu_bar_icon`, `screen_share_private`, `meeting_notifications` (macOS, Windows); `dock_icon` (macOS).
- `cmd_grave_switcher` (macOS, on by default): also replace Cmd+Grave for the windows of one app while `cmd_tab_switcher` is on.
- `appearance`, `accent`, `ui_scale`, `default_panel`, `default_currency`, `window_gaps`, `auto_updates`, `glass.preset` (macOS, Windows), `glass.backdrop` (Windows), `app_icon`, `app_icon_thread` (macOS, Windows).
- `search.files`, `search.clipboard`, `search.hide_row_types`, `search.inline_autocomplete`, `search.fallbacks`, `search.order`, `search.sources`.
- `motion`, `message_seconds`, `sound.timer`, `sound.expansion` (macOS), `keys.numbers`, `keys.emacs`, `keys.cycle_views`, `keys.keep_search`, `actions.hidden`.
- `clipboard.enabled`, `clipboard.enter_action`, `clipboard.link_previews`, `clipboard.retention`, `clipboard.max_items`, `clipboard.max_bytes`, `clipboard.ignore_secrets`, `clipboard.ignored_apps`, `clipboard.ignored_patterns`.
- `extensions.disabled`, `opencode.url`, `opencode.ai_model`, `opencode.password_set` (read-only), `labs.expand_motion`.

`config reset --all` resets all settings (including `summon_hotkey` to `auto` and `hotkey_toggle_visibility` to `false`) while preserving pins, aliases, custom per-item hotkeys, hidden items, `launch_at_login`, and the stored OpenCode password. There is no CLI subcommand for aliases or custom per-item hotkeys; edit those in Settings or via `⌘K` on a row.

Related OpenCode helpers:

```sh
keystack ai-model [get | set provider/model[#variant] | reset]
keystack opencode-url [get | set <url> | reset]
keystack opencode-password [<password> | --clear]
```

## MCP server (`keystack mcp`)

Run `keystack mcp [--socket PATH]` as a stdio JSON-RPC 2.0 server (protocol `2024-11-05`). It exposes 24 tools backed by the same control protocol and offline fallback:

- **Status & UI:** `switchblade_status`, `switchblade_inspect`, `switchblade_screenshot`, `switchblade_logs_tail`, `switchblade_show`, `switchblade_hide`, `switchblade_quit`, `switchblade_switch_mode`, `switchblade_toast`
- **Search & actions:** `switchblade_search`, `switchblade_run`, `switchblade_active_tab`
- **Quicklinks & snippets:** `switchblade_quicklinks_list`, `switchblade_quicklinks_add` (supports `orig_keyword` to update/rename), `switchblade_quicklinks_remove`, `switchblade_quicklinks_save_active_tab`, `switchblade_snippets_list`, `switchblade_snippets_add`, `switchblade_snippets_remove`, `switchblade_import`
- **Settings:** `switchblade_config_list`, `switchblade_config_get`, `switchblade_config_set`, `switchblade_config_reset`

## Extensions (`keystack ext`)

```sh
keystack ext list [--demo] [--json]
keystack ext validate <path> [--json]
keystack ext create <slug> [--template recipe|typescript|blood|look|manifest] [--dir <parent>]
keystack ext install <source> [--yes]    # e.g. github:owner/repo or local folder
keystack ext remove <slug> [--purge]
keystack ext icons [--json]
keystack ext logs <slug>
```

## GIFs (`keystack gif`)

```sh
keystack gif <x.com post | video URL | file> [start-end] [caption...] [--max-kb N]
```

Converts to a looping GIF under the size target (default from `gif.tsv`, else 2048 KB), saves it in the GIF library, and prints `<path>\t<summary>`. Accepts relative local paths such as `./clip.mp4`.

## Isolated headless testing

Use `--demo` with `--headless-daemon` to inspect or test without opening a window, stealing focus, or touching real data:

```sh
SOCK="/tmp/sb-$$.sock"
keystack --demo --headless-daemon --socket "$SOCK" &
keystack --socket "$SOCK" status
keystack --socket "$SOCK" inspect --mode timers
keystack --socket "$SOCK" screenshot /tmp/sb.png
keystack --socket "$SOCK" quit
```
