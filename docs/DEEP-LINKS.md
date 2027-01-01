# Deep links (`switchblade-studio://`)

Keystack registers the `switchblade-studio://` URL scheme so hotkey tools (Hammerspoon, Karabiner),
Apple Shortcuts, and scripts can open views and trigger built-in commands by stable ID without
relying on fuzzy search ranking.

## Routes

```text
switchblade-studio://search[?q=<text>]
switchblade-studio://mode/<view>[?q=<text>]
switchblade-studio://open/<view>[?q=<text>]     # same as mode/<view>
switchblade-studio://<view>[?q=<text>]          # a bare view name, e.g. switchblade-studio://clipboard
switchblade-studio://mode/settings[?tab=<section>]
switchblade-studio://command/<id>
```

Examples:

```sh
# macOS
open "switchblade-studio://search?q=20%25%20off%20150"
open "switchblade-studio://mode/emoji"
open "switchblade-studio://mode/clipboard?q=invoice"
open "switchblade-studio://mode/settings?tab=hotkeys"

# Run a background command without stealing focus from the frontmost app
open -g "switchblade-studio://command/window_maximize"
open -g "switchblade-studio://command/window_left_half"
open -g "switchblade-studio://command/dark_mode"

# Linux (forwards to the running daemon over control.sock, or starts Keystack)
xdg-open "switchblade-studio://mode/emoji"
keystack "switchblade-studio://command/window_maximize"
```

```powershell
# Windows (installer registers HKCU\Software\Classes\switchblade-studio; forwards to the running instance, or starts Keystack)
Start-Process "switchblade-studio://mode/emoji"
keystack "switchblade-studio://command/window_maximize"
```

## Discovering IDs

List every supported view, built-in command ID, policy, and Settings tab for your platform as JSON
(works whether or not Keystack is running):

```sh
keystack commands
```

Command IDs match Keystack's canonical `cmd:<id>` slugs with the `cmd:` prefix removed (for
example, `cmd:window_maximize` is `switchblade-studio://command/window_maximize`). View names match
`--mode` and `keystack mode`.

You can also send a URL to a running instance directly and read the JSON outcome:

```sh
keystack open "switchblade-studio://mode/emoji"
keystack open clipboard              # a view by its word
keystack open translate hola mundo   # the words after the view are its text
```

An unknown view word is named back (`unknown view 'nope'`) and nothing is sent.

## Parsing rules

- **Encoding:** query values use RFC 3986 percent-encoding. Encode spaces as `%20` and `#` as `%23`.
  `+` stays literal so calculator and search queries like `?q=2+2` and `?q=c++` work as typed.
- **Case:** the scheme, route, view name, and command ID are ASCII case-insensitive.
- **Strictness:** URLs are capped at 4096 bytes (`q` at 1024 decoded bytes). Raw whitespace,
  control characters (raw or percent-encoded), invalid `%` escapes, invalid UTF-8, fragments (`#`),
  unknown or duplicate query parameters, and extra path segments are rejected. A single trailing
  slash is allowed.
- **Dev builds:** `Switchblade Dev.app` (`./scripts/build.sh --dev`) registers `switchblade-dev://`
  instead of `switchblade-studio://` so it never takes over your production handler.

## Security model

Any webpage, email, or chat message can open a `switchblade-studio://` link, so Keystack treats every
URL as untrusted and classifies every view and built-in command with a fail-closed policy:

| Policy | Behavior | Examples |
| --- | --- | --- |
| `open` | Shows the panel on that view or empty editor. Pre-filled `?q=` text is never auto-submitted and does not trigger HTTP, AI, or plugin requests. | `mode/emoji`, `mode/clipboard`, `mode/camera`, `command/search_files`, `command/paste_deck` |
| `run` | Runs immediately without showing the panel or activating Keystack (preserving frontmost app focus with `open -g`). Only non-destructive, reversible commands with no clipboard write or external launch. | Window tiling (`window_maximize`, `window_left_half`, …), `dark_mode`, `show_desktop`, `hide_other_apps`, `unhide_apps`, `keep_awake`, `hidden_files`, `confetti`, audio volume/mute/device cycling, media playback, `reindex_files`, `reload_apps` |
| `stage` | Opens Root with the command selected and asks you to press Return. Never executes silently and never pre-arms two-step confirmation, so opening the link repeatedly cannot run it. | `sleep`, `sleep_displays`, `lock_screen`, `screen_saver`, `restart`, `shut_down`, `log_out`, `empty_trash`, `eject_disks`, `quit_frontmost_app`, `restart_frontmost_app`, `quit`, `mic_mute`, `dismiss_notifications`, `pick_color`, `screen_ocr`, `media_copy`, `copy_latest_download`, `join_next_meeting`, hotkey/dock/menu-bar toggles |
| `deny` | Refused outright. | `update_install`, `open_latest_download`, `quit-all-apps`, `quit-all-other-apps`, `mode/plugin`, `mode/uninstall` |

User scripts, extensions, WebAssembly plugins, quicklinks, and arbitrary shell commands cannot be
run from `switchblade-studio://`.

For unattended power, lock, or destructive commands from a trusted local script or hotkey tool, use
`keystack run` over the local same-user control socket instead:

```sh
keystack run cmd:sleep
keystack run cmd:lock_screen
```

## Focus preservation on macOS

Use `open -g` for background commands such as window management. Keystack does not activate
itself when receiving a URL event; it only shows the panel for `open` and `stage` links (or to
show the Accessibility prompt if window management lacks permission). Running `open` without `-g`
asks macOS itself to bring Keystack forward.
