# Actions on built-in rows

Open Actions (Cmd K, or Ctrl K) on a row. Enabled, approved packages appear
in separate groups below the built-ins. Type the package or action name.
Return invokes it. On a red action Return or click asks first; only Cmd Return
(Ctrl Return on Windows and Linux) confirms. Escape cancels. This grants no
shortcut, automatic trigger, or replacement of the built-in action.

## Author a package

Start with the [Blood / WebAssembly](../plugins/markdown-link) or
[TypeScript](../plugins/markdown-link-ts) example. Both add Copy as Markdown Link.

```toml
schema = 2
abi = 1
features = 2
slug = "markdown-link"
title = "Markdown Links"
version = "1.0.0"
wasm = "plugin.wasm"

[capabilities]
clipboard = "write"

[[commands]]
name = "copy"
title = "Copy as Markdown Link"

[[adds]]
part = "file.row.actions"
command = "copy"

[[adds]]
part = "quicklinks.row.actions"
command = "copy"
order = 10
# dangerous = true
```

Use one module (replace wasm with script = "main.ts" for TypeScript). This
feature level supports dedicated row packages, separate from standalone themes.
Each command must be used by at least one addition or [screen declaration](REPLACE_SCREENS.md). Each part/command pair is
unique, with at most 32 per package. Order is a non-negative integer within
the package, default 0. Put dangerous = true on each destructive addition.
Row commands never appear in ordinary search or as link targets.

Each addition requests the right to read just the selected record on invocation.
Review the rights in Settings → Extensions or with `keystack ext approvals`.
An approval binds the complete manifest and module. Changes require review again.
Disabling the package or its source prevents further use. The menu holds a target
fingerprint; a changed selection, permission or module cancels the invocation.

## Data version 1

The command argument (TypeScript: `query`; `action` is the command name) is
one UTF-8 JSON object, at most 32 KiB. It contains `version: 1`, `part` (the
canonical ID), and **only** the following fields. All are strings except the
marked numbers. Oversized records do not appear.

Part | Fields | Where
---|---|---
app.row.actions | name, id (bundle ID or executable name) | Root
file.row.actions | path | Root, File Tools
quicklinks.row.actions | title, address | Quicklinks, Root
ports.row.actions | number (number), process | Ports, Root port results
processes.row.actions | name, pid (number) | Processes, Activity, Root process results
clipboard.row.actions | text | Clipboard history, Root clipboard matches
snippets.row.actions | keyword, name; optional text | Snippets, Root
notes.row.actions | title (never the text) | Notes
contacts.row.actions | name, email, phone (the first of each) | Contacts
tabs.row.actions | title, address | Tabs
bookmarks.row.actions | title, address | Bookmarks
timers.row.actions | name, seconds (number, the whole length) | Timers
events.row.actions | title, start, end (numbers, Unix seconds) | Schedule
windows.row.actions | app, title | Windows
emoji.row.actions | emoji, name | Emoji

For the last eight, **off** removes only what extensions add; the built-in
actions of those screens stay. To hide one built-in action on any row, see
[actions.hidden](settings-file.md#hide-a-built-in-action). A package that adds
actions can never use the internet, so a contact or a note's title stays on
this computer.

Short names note, contact, tab, bookmark, timer, event, window, link, port, process, clip and snippet before .row.actions are also
accepted. The snippet body requires `snippet_text = true` in that addition,
shown separately at approval. The body is not expanded. A tab is offered only
when its browser says that the window is not private: Chromium browsers on
macOS do, Safari and the browsers on Windows do not. No browser window is
offered under Windows, and no window of an app that the clipboard ignores. A
row that holds a recognized key, or that matches one of your clipboard ignore
patterns, is not offered either. No clipboard image,
concealed pasteboard or recognized secret is offered, even when history's
secret filter is disabled. No guest code runs at menu open or while drawing.

The only optional capabilities here are `clipboard = "write"` (plain copy,
not paste) and `notify = true`. Emit a copy or toast, at most one of each.
Scripts still return a valid view, which is discarded. The launcher buffers
effects until success and rechecks the target and approval. No network, stored
state, history, selection, timers or background runs. A bad result, trap or
turn exceeding one second discards the effects and labels the failed action.
Reopen the menu to retry. Never include sensitive values in messages.

## Check without user data

From a checkout set `KEYSTACK_SDK=$PWD` and run `keystack ext test plugins/markdown-link`
or `keystack ext test plugins/markdown-link-ts`. The runner supplies invented
rows for each addition and discards all effects. TypeScript needs the bundled
script worker; the source example references the checkout's host declarations.

For the offscreen menu specimens, set HOME and SWITCHBLADE_HOME to empty
temporary directories. Run `keystack --demo --headless-mode quicklinks --headless-card row-actions --headless-render /tmp/menu.png`.
Repeat with `row-actions-confirm` and `row-actions-failed`. These specimens use
made-up metadata and cannot run code. The first shows the two actions below the
native ones, the second a red keyboard-only question, the third a timeout label.
