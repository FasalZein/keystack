# Change one part of Keystack

Start with a wish, for example “Show **Stand up and stretch** below search.”
An extension can add a footer line; it cannot replace the search field or
hide a warning. Use a new package, not an edit to Keystack or someone's
installed files. The person decides what to enable.

Other icons for folders, files and the other built-in tiles are a package of
drawings: see [Icons](ICONS.md).

For native cards, button order and labels, see the example packages in
[Designs](DESIGNS.md). `keystack ext create my-look --part snippets.screen`
starts a layout of your own for that screen. A layout never receives row
contents or runs a command to paint. Copy Row Summary is a separate action.

## Start without extensions

Quit and launch with `--safe-start` to skip extension and script discovery for
that launch. Or press Shift F9 on the main launcher, then quit and reopen.
The keyboard request is for the next live launch only. A demo does not use it.
If the app cannot save that request, use the command line. To resume normal
discovery quit and launch again without the flag. Your settings and privacy
switches stay in place.

## Ask for a change

In the launcher press Cmd K (Ctrl K on Linux or Windows), search for **Change
This Screen** and press Return. Ask AI opens a draft with a suggested part,
its data shape and a starter command. Add your wish and review it before
sending. It doesn't attach a selection or copy what's on screen, and asks you
to start a new thread when an earlier conversation is still open. If the
screen has no extension point yet, the menu says so.

## Find the smallest change

Some wishes need no extension. Movement, message time, sounds, the order of
search and hiding one built-in action are settings: see
[settings.toml](settings-file.md#motion-messages-sounds-and-the-order-of-search).

Use a trusted checkout matching your launcher. Put the launcher on PATH as
`keystack` (or use the absolute path to `.build/switchblade`). Set
`KEYSTACK_SDK` to the checkout's absolute path. TypeScript examples need
`tsc` on PATH and the bundled script worker. Blood examples also need the
checkout's pinned toolchain, Bash and wasm-ld 22 or newer.

~~~sh
keystack ext parts
keystack ext parts show root.footer --json
~~~

Look for a nonempty `create`. Read `shape`, `rights` and `limits`; `docs` is the
specific contract relative to the checkout. Only **allowed** works today:
**off** alone means a personal switch, not a template. For example, you can
wrap Calculator history, add an action on a selected clipboard item, or
draw Clipboard history your own way, not change what it keeps. If no part
matches, stop and explain which part is missing.

## Make and check it offline

In a fresh temporary folder, use a unique short lowercase slug with hyphens.

~~~sh
keystack ext create stretch-break --part root.footer
keystack ext test stretch-break
~~~

In `stretch-break/main.ts` change the string `One thing at a time` to
`Stand up and stretch`. The same text appears in the footer and copies on
request. Keep it to one line of at most 64 UTF-8 bytes. Give the package a
recognizable title in `switchblade.toml`. To remove copying, delete the copy
command, the actions line and clipboard capability, and remove the host call.
Other templates may use `plugin.blood` or only `switchblade.toml`.

~~~sh
keystack ext test stretch-break --json
~~~

Fix errors and repeat. Use invented data, never the person's query or
history. This checks the manifest and builds source where necessary; it uses
synthetic inputs for parts such as the footer. It doesn't prove a particular
layout, a live schedule or an AI reply. Report the folder, exact changes,
rights and test result. **Agents stop here.** Never approve, keep, change
settings or publish to a real profile on the person's behalf.

## For the person trying it

After review, run `keystack ext dev stretch-break` from that same folder to
watch the source and stage it in your extensions directory. Keep the source
separate. Open Settings → Extensions, check the exact package and permissions
and approve only if you agree. Return to empty search to see the line. The
host can give status messages priority. A changed version needs fresh review.
Screens and presets require your explicit choice too. For example, find
`calculator.history` in Extensions and cycle through the choices to your
approved package. Stop the watcher with Ctrl C; this does not uninstall it.

Open the enabled extension’s review again. **Keep** returns to the list with
this version still approved and enabled. **Undo** asks before turning it off;
confirm with Cmd Return (Ctrl Return on Linux or Windows). Built-in parts
return immediately. Approval and settings stay saved, so you can switch it
back on later. Use **Remove approval** to withdraw permissions instead.
These choices use the existing switches; there is no separate trial timer or
saved trial status. Packages that need no approval use the usual on/off switch.
