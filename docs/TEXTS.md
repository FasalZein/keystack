# Launcher keys and translations

A preset adds an option, not a new default. Try [Page keys](../plugins/page-keys):

```sh
keystack ext test plugins/page-keys
keystack ext install plugins/page-keys
```

Reload extensions. In Settings → Keyboard, use Left or Right on **Preset**
to cycle through Default, Neovim and enabled package IDs in discovery order.
Or put this in settings.toml:

```toml
[keys]
preset = "ext:page-keys"

[keys.map]
half-page-down = ["f9"] # personal choice; replaces this preset’s F8
```

Select Default to stop using a preset without resetting your shortcuts. Disabling
or removing the package also falls back to Default; Keyboard shows a notice.
The saved ID is kept in case the package returns. As with commands, the first
package registered for a slug wins. Different slugs never merge.

## Write a preset

In switchblade.toml use schema 2, ABI 1, features 2, a slug, a title and just
one [keys] table. Its keys are the [search action names](settings-file.md),
each with one to eight shortcuts checked by the launcher’s recorder for this
system. For example, `half-page-up = ["f7"]`. Invalid or conflicting shortcuts
reject the entire package. Start from Default; personal keys win both for the
same action and for the same chord. Search shortcuts do not register global
hotkeys or replace Escape, confirmation or the Settings shortcut.

No scripts, WebAssembly, commands, settings or capabilities in a data package.
Nothing runs at install time or on keypress.

## Translate the launcher

Search hints, empty pages, footers, action names and common short messages of
the built-in screens are in the table too, and so are the titles of pages, the
name at the left of a footer, filters and counts. Words about missing rights, passwords,
failures and deleting stay in English. So do Cancel, Save and the other answers
in a footer that also offers something outside the table. The screen of an
extension keeps its own words, and a name of yours is never looked up. A screen
reader says what the screen shows.

Settings is in the table as well, in the launcher and in its window: sections,
titles, help, choices, the hints of fields, the Actions menu and the footer. A choice is only shown in the
language; settings.toml keeps the English value, and a search in Settings finds
a line by both. Some lines stay in English on purpose: the permissions and what
the system says about them, the server password, the switch for shell commands,
and everything that deletes. Names stay too: models, color presets, search
engines and keys.

Built-in commands have their name in the table, in search and in the lists of
Settings. A search finds a command by that name and by the English one; its
hotkey, its alias and `keystack ctl run` use the same id and English title as
before. Commands that ask first, delete, quit, paste or use the camera keep
their English name. The line beside a command, the kind at the right of a row
and the lines of Settings in search are in the table too. "Run" itself is not:
the footer says just the name of the command. The offers under an empty result (“Ask AI about …”), Keep
Awake and the built-in features in the list of extensions have their words as well.

Every short message meets the table in one place, `message_said`. It is looked up
whole, or by the longest entry that fits around a name: “Copied Report” uses
`Copied $name`, and “Report” goes in as it is. A message after a change needs no
entry for each setting: `$name on` and `$name off` take its title. Times are
entries with the unit at the number, such as `$nm ago`.

When the language is switched off or changed, the open list, the menus, the
Settings window and a message on screen change at once.

### What stays in English on purpose

| Words | Why |
|---|---|
| Questions, approvals, confirmations and their answers | a package could make a person agree to something else |
| Failures, and every message with a word of one (“couldn’t”, “missing”, “unavailable”) | the exact words help to find the cause, and a package could hide it |
| Rights, passwords, tokens, encryption, the switch for shell commands | a package could hide what is allowed |
| Deleting, clearing, the Trash, and what comes back from it | nothing that removes data may look harmless |
| “Paste”, “Run”, and commands that ask first, delete, quit, paste or use the camera | Return would do something the words do not say |
| Features about rights, approvals, passwords and links | they guard the rest |
| Messages with two names, or with a second sentence behind a name | an entry has one place; half a sentence would stay English |
| What the demo says it would do | it is made from the English words |
| Names: yours, of apps, sites, extensions, models, colors, search engines, keys | they are not Keystack’s words |
| What an extension, a script or another program says | the same |
| The Language control | the way back must be readable |

Run `keystack ext strings` to print a TOML table with every supported
English label. Start with the first six lines of the [German
example](../plugins/deutsch/switchblade.toml), give your package its own slug
and title, then append the table. Keep the keys as printed; edit the values
or leave out entries to keep the original wording. For example:

```toml
[strings]
"Actions" = "Aktionen"
"$n results" = "$n Treffer"
"1 snippet" = "1 Textbaustein"
"$n snippets" = "$n Textbausteine"
"Opened $name" = "$name geöffnet"
```

A count has two entries, one for exactly one thing and one for every other
number, zero included. A value made of several pieces, like “2,000 items, 512
MB”, is looked up piece by piece. Put `$n` or `$name` where your language wants it; the
name itself is shown as it is. Where English says “2 of 9 snippets”, a
translation shows 2/9 in the place of `$n`.

Use plain, single-line text up to 96 UTF-8 bytes. Keep any placeholder
(`$n`, `$name`, `$query` or `$key`) exactly once. No extra dollar signs. One invalid
entry rejects the package. Keep short controls short and check the result:

```sh
keystack ext test plugins/deutsch
keystack --demo --demo-strings plugins/deutsch/switchblade.toml --headless-render deutsch.png
```

After installing the package and reloading extensions, open Settings →
General → Language. Use the arrow keys or Return to cycle through English
and the enabled packages, in discovery order. Or put this in settings.toml:

```toml
[text]
strings = "deutsch" # use "" to restore English
```

Only one package is active. Disabling it or removing it restores English.
The first set of labels covers launcher search, section headings, footer,
empty states, common action names and Settings. Search results, your data,
extension content, permission questions, approvals, confirmations and the
Language control stay as they were. English action names still work in
Actions search. “Paste” and “Run” cannot be translated either, so no package
can hide that Return puts text into another app or starts something. A package
can change what the other labels say; choose one you trust.

## Offscreen check

From the checkout, use a fresh temporary HOME and SWITCHBLADE_HOME. These
commands preview just the given data file without installing anything:

```sh
preview() {
    keystack --demo --demo-strings plugins/deutsch/switchblade.toml "$@"
}
preview --headless-render root.png
preview --headless-render search.png --headless-query safari
preview --headless-render empty.png --headless-query qwertyuiopasdfghjk
preview --headless-render actions.png --headless-query safari --headless-actions-query ""
preview --headless-render filtered.png --headless-query safari --headless-actions-query "copy path"
preview --headless-render settings.png --headless-mode settings --settings-tab appearance
```

Check that Safari keeps its name, the empty-state query is literal, and the
English action search finds **Pfad kopieren**. To render Keyboard before and
after removal and General after selecting German, point `KS_TEXTS_PROOF_DIR`
at an empty directory and run `./scripts/test.sh src/parts/texts_keys_tests.blood src/parts/texts_strings_tests.blood`.
