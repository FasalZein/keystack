# Edit Keystack settings in a file

Run **`keystack config file`**. It prints the path and, only if the file is
missing, creates it from the current settings. Open that path in any editor.
For example, in a shell with `EDITOR` set:

```sh
"$EDITOR" "$(keystack config file)"
```

The usual path is `~/.switchblade-studio/config/settings.toml`. With
`SWITCHBLADE_HOME` set, it is `$SWITCHBLADE_HOME/config/settings.toml`.
Keystack uses the private file writer (0600 on Unix). Keep it private when
saving in your editor too. You don't need this file to use Keystack.

## What to edit

The generated file explains each writable setting. Defaults start commented
out. Remove the leading `#` from an assignment and edit its value. For example:

```toml
window_gaps = 12  # points, or pixels on Windows
appearance = "dark"
search.files = false
clipboard.ignored_patterns = ["internal-*", "draft#*"]
```

Save the file. Keystack checks for changes in its normal event loop, including
saves that replace the file by rename. No restart or reload command is needed.
Use `keystack config get window_gaps` to check the result. `keystack config list`
shows the setting types, defaults, choices and platform restrictions.

- Active assignments win at launch and whenever the file changes. Keystack
  still stores settings in `overrides.tsv`, `glass.tsv` and the system login item.
  Commenting out a line or removing the file stops supplying that value; it
  **does not undo** an applied setting. Use `keystack config reset window_gaps`
  to restore its default. `reset --all` still preserves the login item.
- Changes in Settings or via `config set` and `config reset` update the matching
  line, keeping inline comments, order and unrelated lines. Keystack activates
  the generated default or inserts an assignment if the key is missing. Custom
  glass slots stay in the glass store; choosing one comments out an active
  built-in preset. Extension-specific preferences aren't part of this file.
- Keystack rechecks the source before atomically replacing it. If it finds a
  newer version, it reapplies just its changes to that version. If the file
  keeps changing or can't be written, check the log and retry when it's stable.

## Launcher search keys

These local bindings work in the main launcher, including File Search. They do
not register system-wide hotkeys or change the keys for tools, forms, dialogs,
permissions or the Actions filter. Without configuration nothing changes.

```toml
[keys]
preset = "neovim"  # or "default"

[keys.map]
move-down = ["ctrl+n", "down"]
open = ["f8"]
actions = ["f9"]
```

With **neovim**, Escape leaves the search box and enters Normal mode without
clearing the query. There, use j/k to move, g g to go to the first result,
Shift+G for the last, Return or l to open, i, a or / to type again, and Escape
or q to hide the launcher. Any other key interrupts g g. In either mode:

| Action | macOS | Windows and Linux |
|---|---|---|
| Down | Ctrl+N or Ctrl+J | Ctrl+N or Alt+J |
| Up | Ctrl+P or Ctrl+K | Alt+P or Alt+K |
| Half page down / up | Ctrl+D / Ctrl+U | Ctrl+D / Ctrl+U |
| Delete previous word | Ctrl+W | Ctrl+W |

On Windows and Linux, Ctrl+P still pins, Ctrl+J opens an OpenCode session and
Ctrl+K opens Actions. On macOS Ctrl+D and Ctrl+U replace the search box's
forward-delete and delete-to-start shortcuts only in this preset.

An action's list replaces its preset shortcuts in both modes. For example,
the example above replaces j and Ctrl+J (Alt+J on PC). Return, Escape and plain
Up/Down always remain available for open, back and movement. Use `[]` or
`keystack config reset keys.map.open` to restore the preset for that action.
To change presets use `keystack config set keys.preset default`. As with other
settings, deleting a line does not reset it.

Actions: `move-down`, `move-up`, `page-down`, `page-up`, `half-page-down`,
`half-page-up`, `first`, `last`, `open`, `actions`, `back`, `delete-word`,
`clear-search`. Up to eight keys per action. Use F1–F20 or an available
modified letter (`ctrl`, `cmd`, `alt`, `shift`; join with `+`). Plain text,
editor and launcher shortcuts, and another action's keys in either preset are
reserved. Unknown actions, invalid keys and conflicts report a line number;
other valid assignments still apply. Existing shortcuts can be included by
name, e.g. `down`, `pageup`, `home`, `end`, `return`, `esc` and `alt+backspace`.
The OS may intercept some combinations before Keystack receives them.

## Motion, messages, sounds and the order of search

Settings has a line for each of these six. In the file:

```toml
motion = "none"          # system, less (fades only) or none
message_seconds = 8      # 3 to 15; a failure stays twice as long
sound.timer = "deep"     # standard, soft, bright, deep or none
sound.expansion = "none" # macOS, when "Play a sound" is on for text expansion
search.order = ["matches", "snippets", "guesses", "offers"]
search.sources = ["files", "apps", "commands", "links"]
```

The answers and the best match always stand first. **search.order** sorts the
groups under them: `snippets` (snippets and files), `matches` (apps, commands
and the rest), `guesses` (Did you mean) and `offers` (Use it with).
**search.sources** says what wins when two results match about equally well.
Each place is worth 300 points, so a clearly better match, a pin and an exact
alias still win. Names you leave out follow in their usual order. Same search,
same order, every time.

A chosen timer sound is a sound of the system, never a file. On macOS Keystack
plays it beside the banner, so a Focus that hides the banner doesn't mute it.
Linux asks the desktop for a sound of its theme. Windows plays one of its
system sounds. Undo for a delete lasts as long as its message, which is why a
message can't stay shorter than three seconds.

The navigation card on the Keyboard page is in the file too:

```toml
keys.numbers = "10"      # 9, 10, pins or off
keys.emacs = true
keys.cycle_views = true
keys.keep_search = "60"  # seconds: 0, 15, 60 or 300
```

## Hide a built-in action

```toml
actions.hidden = ["copy-path", "clipboard.row.actions/pin"]
```

Write the English name of the action in small letters with dashes, alone to
hide it everywhere or after a part to hide it there. The action leaves the
Actions menu; its keys keep working. The first action, which Return runs, and
Change This Screen always stay. Settings shows how many are hidden under
**Hidden Actions**; choose None there to bring them all back, and Undo to hide
them again.

## Built-in parts

Run `keystack ext parts` or `keystack ext parts show ports.screen --json` for the
[parts catalog](PARTS.md), including the current state, allowed changes and
reasons for locks. Only parts with **off** in the Allowed column support this:

```toml
[parts]
ports.screen = "off"
activity.screen = "built-in"
```

The dotted spelling works with previous versions, which preserve and ignore
it. This version also accepts `"ports.screen" = "off"` inside `[parts]`. An open
inspector closes when switched off. This does not delete named ports or remove
stored hotkeys. Unlike settings mirrored to overrides.tsv, part choices live
only here: remove the line or use `"built-in"` to restore the part. Check the
log for unknown ids, unsupported values and locked parts; edits to unrelated
settings preserve those lines.

## Format and errors

Use a regular UTF-8 file up to 1 MiB, with LF or CRLF endings. The supported
TOML subset uses one assignment per line: bare or dotted keys, quoted strings,
booleans, decimal integers and arrays of quoted strings. A simple section
like `[search]` followed by `files = false` is also valid, as is `[keys.map]`. Don't mix a section
with dotted declarations of the same table. Unknown keys in this syntax are
ignored and preserved. Multiline values, floats, dates, inline tables and
arrays of tables are not supported.

**Check `keystack logs --limit 20`** for the first problem, for example
`settings.toml:2: expected '=' after key`. Correct it and save again.

1. An unreadable file, syntax error, duplicate key or secret entry blocks the
   **whole document**. Nothing from it is applied. The running app keeps the
   last good state; at startup it keeps the stored settings. Offline config
   commands report the file error rather than overwriting it.
2. If the whole document parses, each known setting is validated separately.
   A bad type or out-of-range value keeps that setting's last good value.
   Other valid settings still apply. For example, `window_gaps = 70` is rejected
   but `search.files = false` still takes effect.

Never put credentials here, even in comments. The file omits password status,
rejects secret keys such as `opencode.password` and refuses OpenCode URLs with
embedded credentials. Use `keystack ctl opencode-password` instead.

## Check the flow without a window

In a temporary home, set `SWITCHBLADE_HOME` to a fresh directory. Launch
`keystack --demo --headless-daemon --socket "$sock"` with a unique socket.
In another terminal with the same environment, use these steps:

```sh
keystack ctl --socket "$sock" config file
# In the printed file, change the commented window_gaps line to: window_gaps = 16  # keep
keystack ctl --socket "$sock" config get window_gaps   # 16
keystack ctl --socket "$sock" config set window_gaps 23
# Verify the line now reads: window_gaps = 23  # keep
# Add a line containing just "broken" and save.
keystack ctl --socket "$sock" logs --limit 20         # line number and reason
keystack ctl --socket "$sock" config get window_gaps   # still 23
keystack ctl --socket "$sock" quit
```

Normal demo runs and screenshots do not watch your settings. The headless
check opts in by using both `--demo --headless-daemon` and an explicit
`SWITCHBLADE_HOME`.

## Ignore files in the file index

`search.file_ignore_files` (on by default; `GI` in overrides.tsv) makes the file index leave out what a folder's `.gitignore` and `.ignore` leave out (negation, folder-only and anchored lines, `**`). The full walk and watcher updates (new files and new folders) follow them. Ignore files are read during indexing, never watched: a changed `.gitignore` counts at the next full walk. Switching the setting re-reads the index.
