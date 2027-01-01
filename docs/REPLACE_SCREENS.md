# Replace a screen or add a footer

[Answer ledger](../plugins/history-ledger) puts the answer first in Calculator
history. [History counter](../plugins/history-count) leaves the list alone
and adds a count in the footer. [Word card](../plugins/word-card) shows the
first definition in Dictionary. All three are TypeScript packages.

## Choose and undo

Install a package as usual. In Settings → Extensions, review the version and
its permissions, or use `keystack ext approvals` then `keystack ext approve history-ledger`.
Approval covers the exact manifest, module and permissions. It does not select
a screen. In Settings → Extensions, search for `calculator.history` or
`dictionary.screen`: the button names what it takes next, and Actions names
every package. The launcher's own list (`parts calculator.history`) only turns
the screen off and back to built-in. Or edit settings.toml:

~~~toml
[parts]
"calculator.history" = "history-ledger"
"dictionary.screen" = "word-card"
~~~

Remove a line or set it to `"built-in"` to undo. `"off"` disables the screen.
The previous settings reader reports a part error on a package name, keeps
the previous on/off value (built-in on fresh launch), and reads the rest of
the document. Restore the built-in value before editing parts there.

`keystack ext parts show calculator.history --json` checks the choice and
approval without running code. A missing, disabled, changed or unapproved
package falls back to the built-in screen. If the turn fails, times out or
returns an invalid view, the original content remains available. Check the
part in Settings or run `keystack ext logs history-ledger`. Reopen the screen
to retry after fixing the problem and approving the new version. Every
replacement stops while the part `root.extensions` or `plugin.screen` is off;
your choice stays saved.

## Author a screen

~~~toml
schema = 2
abi = 1
features = 2
slug = "history-ledger"
title = "Answer ledger"
script = "main.ts"

[[commands]]
name = "show"
title = "Answer ledger"

[[replaces]]
part = "calculator.history"
command = "show"
mode = "replace"
~~~

Use one declaration per screen per package. Only the IDs on this page are
accepted. No approval, password, confirmation, or input surface can be
replaced. Use `wasm = "plugin.wasm"` instead of script for WebAssembly.
These commands are not independently invokable. Packages can also declare
[[adds]] for [row actions](ROW_ACTIONS.md), never a theme. A screen turn
gets no clipboard, notification, network, storage or other capabilities;
even clipboard write and notify requested for row actions cannot be applied.

Each turn gets a version 1 record as UTF-8 JSON (32 KiB maximum) in the
command argument, or `query` for scripts with `action` set to the command.
The host owns search, Back, Escape, selection, actions and all effects.
Guest actions are not supported. An isolated turn must finish within one
second. Drawing uses only the last checked result.

* Calculator history: `{"calculations":[{"expression":"2+2","result":"4"}]}`.
  These are the filtered display rows in order, not clipboard values or the
  search text. Return one list section with exactly one item per calculation,
  IDs `"0"`, `"1"`, … in order, a nonblank title and optional subtitle and
  icon. Copy, Paste and Delete still target the corresponding original row.
  For an empty history return a short nonempty detail instead.
* Dictionary: `{"word":"lake","entry":["A body of water."]}`. Only a completed
  lookup in Definitions is replaced. Entry is an array of the sense definitions,
  not recent words, search drafts or lookup history. Return a nonempty detail
  whose markdown fits one panel. Loading, misses and other tabs stay native.
* With `mode = "wrap"` return a detail whose markdown is one plain text footer
  label (up to 64 UTF-8 bytes; keep it short). The built-in content is implicit:
  this ABI does not support nesting or rearranging a native screen inside a
  guest tree. The existing footer shortcuts and transient feedback still win.

## Offscreen check

Run `keystack ext test plugins/history-ledger`, `keystack ext test plugins/history-count`
and `keystack ext test plugins/word-card` from the checkout. These checks use
invented data. The bundled script worker and tsc on PATH are required.

For an isolated visual check set HOME and SWITCHBLADE_HOME to separate new
empty temporary directories. Copy the example folders under
`$SWITCHBLADE_HOME/config/extensions/`, approve the example versions and write
only the example choices to `$SWITCHBLADE_HOME/config/settings.toml`. Start
`keystack --demo --headless-daemon --socket <private-socket> --headless-mode calc-history`.
Use `keystack ctl --socket <private-socket> screenshot <absolute.png>`. Look for
answers first. Edit the copied script: after the next settings poll take a
second screenshot and check that the original expression-first rows returned.
Select history-count instead to see a native list with a count. Use
`ctl --socket <private-socket> mode dictionary` to inspect the word card.
Quit the daemon with `ctl --socket <private-socket> quit`.

## Native lists

Try [Status first](../plugins/status-first): `keystack ext create my-list --part timers.screen`,
then `keystack ext test my-list`. Select the approved package as above. Run the
same offscreen flow with mode `timers`: look for the time before each name;
revoke the demo approval and check that the native names return. Repeat the
flow for each ID below, with the part's first word as the mode (for example,
`--headless-mode ports` for `ports.screen`). The personal example adds `›`
before each name. Use demo data and isolated directories only.

To exercise fallback, in the **copied** timer example, change the body of
`main` to `throw new Error("demo");` or return a single list item with a
made-up ID. Review and approve each new demo version. Look for the native
names and “Using built-in” in the daemon logs. For a wrapper, use
`mode = "wrap"` and return `{kind:"detail",markdown:"Kitchen timers"}`.
The original list stays; the new words appear in the footer.

A nonempty list sends `{"rows":[{"id":"0","title":"Tea","subtitle":"00:45"}]}`.
IDs are row numbers from `"0"` on; they say nothing about the item behind the row.
Return one list section with exactly those IDs in order. Only the name cell
is replaced (one plain title, 96 bytes maximum). A made-up ID, missing row,
duplicate or action rejects the view. Labels never become action targets.
Each list supports at most 128 rows and 32 KiB in a single record. Larger
lists stay native; narrow the search before trying a replacement. Only a
change to the projected record starts another turn. The host rechecks the
native identities before a shortcut or click. If another item took the same
slot since the last frame, the action is cancelled. A timer deletion, tab
close, note or Quicklink deletion asks about the original name. Confirm with
Cmd Return on macOS or Ctrl Return on Windows and Linux.

Search, empty states, controls and confirmations stay native. Wrap returns
the same short footer detail as above. Clipboard and Snippets are not
replaceable because they can contain passwords.

* `timers.screen`: row number, name, and remaining clock with paused or done state.
  The selected timer's native name and controls stay in the top panel.
* `ports.screen`: row number, process name and listening port. No aliases, addresses, paths or arguments.
* `activity.screen`: row number, name and displayed CPU and memory, or PID in the details list.
* `processes.screen`: row number, name and port, PID, CPU and memory. No command lines.
* `weather.screen`: one row replaces the condition caption with the selected condition and rounded temperature. No search or location.
* `storage.screen`: one summary row (item count and total size) replaces the heading. No names or paths. Scans and cleanup review stay native.
* `audio.screen`: row number, name, input/output direction and default state. No hardware UID or fingerprint.

### Personal lists

[Marked names](../plugins/marked-names) adds a marker before each title. Each list requires its own permission as well as the explicit package choice. Use the same `ext create` and `ext test` steps, substituting the part ID.

On every list with row numbers, a row that holds a recognised key or matches one of the person's clipboard ignore patterns is left out of the record. It stays on the screen in its place, under its own name, and the numbers you get have no gap.

* `quicklinks.screen`: row number, saved name and keyword. No URL, launch arguments or editor fields.
* `bookmarks.screen`: row number, display title and browser. An untitled bookmark may use the shortened URL as its display title. No separate address or folder.
* `notes.screen`: row number, title and **full saved text** in `subtitle` for filtered Quick Notes. Editors, failed or partial loads, hidden files, trash and the note chooser stay native.
* `schedule.screen`: row number, title and displayed time range. No meeting links, locations, notes or permission prompts.
* `contacts.screen`: row number, display name and empty subtitle. No address book ID, phone, email or photo field. A missing card ID keeps the list native. Limited-access warnings take precedence over a custom footer.
* `tabs.screen`: row number, title and browser. No separate address field. If a provider only gives tab positions, two tabs with the same address share one name: the native one when yours differ, and closing one is left to the browser. Only tabs of a window that the browser itself calls normal are sent: Chromium browsers on macOS say it, Safari and all browsers on Windows do not. The person still sees every tab, with its own name, and the footer says "Some tabs are not shown to the extension". It gives no number, because a browser that does not say counts as private too. `keystack ctl` does not repeat the line. With no normal tab in the list the package does not run.
