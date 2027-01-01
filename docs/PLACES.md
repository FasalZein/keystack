# Places for extensions

## Review the surface list

For a new source file with native paint, hit testing, UI elements or speech,
add its path, a tab and the owning ID from [PARTS.md](PARTS.md) to
[site_owners.tsv](../src/parts/site_owners.tsv). Shared host primitives take
`host: ` and a reason instead. Run this from the workspace root:

```sh
SB_PART_SITES=/tmp/parts.tsv ./scripts/test.sh src/parts/sites_tests.blood
```

The report counts matching source lines by producer file in the app's Blood
code, not runtime widgets. It cannot see a new drawing primitive until it is
added to the scan, distinguish children in one file, or inspect platform code.

## A group on Root

[Desk cards](../plugins/desk-cards) adds two writing starters between pins and
suggestions only when Root is empty. Use schema 2, ABI 1, features 2. Declare a
script or WebAssembly module and its commands as for [row actions](ROW_ACTIONS.md).


```toml
[[adds]]
part = "root.groups"
command = "list"
actions = ["recap", "plan"]
order = 10
```

The title of the list command labels the group. Return one list of up to eight
items with distinct IDs from actions. Keep titles to 96 UTF-8 bytes and
subtitles to 128. No guest actions on the view. Return or click runs the
corresponding command of this package; those commands cannot run from links
or ordinary searches. Use only non-destructive copy or toast actions. No
query, selection or clipboard contents go to these commands. Rendering grants
no effects at all. A bad view or a turn over one second leaves the built-ins.

Review and approve the exact manifest and module in Settings → Extensions.
Switch off the package, its list command or root.groups to remove it. Each
package can add one group. Lower order comes first (default 0), then package
slug ascending. Reload to retry after a failure. Check the extension page or
`keystack ext logs desk-cards` for the reason.

## A line in the footer

[Focus line](../plugins/focus-line) adds a short reminder. Declare one footer
renderer in the same kind of package:

```toml
[[adds]]
part = "root.footer"
command = "line"
actions = ["copy"]
```

Return a detail with one plain line of markdown, up to 64 UTF-8 bytes.
Omit actions for text only, or name one command. Click the text, or use
Actions (Cmd K or Ctrl K), search for the line and press Return. The footer
uses the first fitting line in the same order as the groups; Actions lists
all enabled footer commands. Native status, hints, toasts and confirmations
have priority. Turn off root.footer or the extension to hide it.

## A page in Settings

[Writing pace](../plugins/pace) is a text-only footer with two preferences.
Open Settings → Extensions, search for Writing pace and press Down, Return.
Review and approve the exact version. Its Settings card appears on the same
page, below the command switches. Use the arrows and Return to cycle a
choice, toggle a switch or edit text. Turn off the extension or remove its
approval to remove its settings and contributions. Pages follow the normal
Extensions order (source, then sorted package directory within a local source).
No switch is needed on Settings itself: it stays available for recovery.

Add package-wide settings to a features 2 group or footer package. A separate
`[[adds]]` for settings.pages is not needed. Each setting needs a unique name
and a short title. Use text, checkbox or dropdown only; no passwords, file
paths, folders or command scopes.

```toml
[[settings]]
name = "duration"
title = "Focus duration"
type = "dropdown"
options = ["15 minutes", "25 minutes", "40 minutes"]
default = "25 minutes"
```

With preferences, the rendering command receives a JSON argument (the
`query` variable for scripts) like `{"settings":{"duration":"25 minutes"}}`,
never the launcher search. Checkbox values are the strings "true" or "false".
Without preferences the argument is empty. Click and Return commands always
get an empty argument. Changing a preference discards the old view and runs
the renderer again. Use a separate package name for a new purpose: as with
level 1, saved preferences belong to the extension ID.

## Offscreen check

From the checkout, with KEYSTACK_SDK set to the checkout and HOME and
SWITCHBLADE_HOME set to fresh temporary directories, run
`keystack ext test plugins/desk-cards`, then repeat for `plugins/focus-line`
and `plugins/pace`. These use defaults and discard effects.
Copy plugins/desk-cards under $SWITCHBLADE_HOME/config/extensions/, run
`keystack ext approve desk-cards` and start
`keystack --demo --headless-daemon --socket <private-socket>`.
Take a picture with `keystack ctl --socket <private-socket> screenshot <absolute.png>`.
Check Writing starters appears, enter a search and check it disappears.
Use `keystack ctl --socket <private-socket> quit` to stop the daemon.
Repeat with focus-line and verify that the reminder disappears after
`keystack ext revoke focus-line` on the next settings poll. For the full
Settings window, set KS_PICTURES_DIR to an empty temporary directory
and run `./scripts/test.sh src/studio/ks_settings_pictures.blood` to draw it
offscreen, with the other pictures of Settings that need made-up files.
