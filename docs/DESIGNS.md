# Native designs

A design is a layout, not a callback. A package with just a manifest needs no SDK, script, or module. The launcher parses and validates the layout before registration. A layout gets no access to the clipboard or the network. Its bindings are filled in the launcher using the same privacy rules as Inspect.

Try [Clip cards](../plugins/clip-cards/switchblade.toml), [Quiet launcher](../plugins/quiet-root/switchblade.toml), or [One button](../plugins/one-button/switchblade.toml). A manifest change needs a new approval. Replacement also needs a choice in settings.toml:

```toml
[parts]
"clipboard.screen" = "clip-cards"
"root.screen" = "quiet-root"
```

Or pick it with a click: in Settings, Extensions, search for the screen and open Actions. Cmd Z takes a pick back to exactly what was there. Choose a single piece of Root or Clipboard instead with `"clipboard.footer" = "clip-cards"`. Before and after contributions split the native slot without taking it over. They follow the package switch and approval. To remove a replacement, remove its setting. To turn off all contributions from a package revoke its approval or disable it. Start with `--safe-start` to bypass all packages for a launch.

Root, Clipboard, Snippets, Emoji, GIFs, Windows, Menu items, Bluetooth, File tools, Widgets and Processes can be drawn; Translate and System monitor give their footer. Each is chosen whole by its screen ID, for example `"snippets.screen" = "snippet-cards"`. See [Parts](PARTS.md) for piece names and bindings. Three samples cover them: [Snippet cards](../plugins/snippet-cards/switchblade.toml), [Pictures with names](../plugins/picture-names/switchblade.toml) for Emoji and GIFs, and [Calm lists](../plugins/calm-lists/switchblade.toml) for the rest.

A press on a designed row does what Return does there. Stopping a process still asks. Editors, permission pages and questions are always the built-in ones. Header pieces cover the trailing control, not the search input. Search entry, confirmations and recovery stay native. The actions menu opens over the design. A question in that menu, a script that waits for its second Return, and every editor (an alias, a shortcut, a clip) stand on the built-in page, so nothing a package drew stands beside a question. `src/design/ours.blood` is the one list of them; a new screen or layer is ours until it is sorted there. A chosen design is there from the first frame after the start.

A designed footer keeps the round menu button at its left end and Actions at its right end; the design gets the room between. To place them itself, it uses `{"menu":true}` and `{"actions":true}`. The menu button needs 36 by 36 points, Actions needs 36 points of height and its words and keys in width (about 120, more in some languages and with other keys; 150 is safe). Where a slot is smaller, hidden by `show`, or something else is drawn over it, the built-in footer stands there. A press on either is never the package's. Buttons at the end of the row share one pane with Actions; give each room for its title and its keys, or the keys are left out. A plain report ("Copied") takes the place of the longest run of words and space and no button moves. Without 160 points for it, the built-in footer shows the message. A question ("Press ↵ again to run ...") always stands in the built-in footer, whole: its hints give way. So does a message whose kind nobody has sorted (`MessageKind` in `src/app/app_toast.blood`).

## Tree

The `tree` field is literal JSON in TOML, up to 32 KiB. Use one kind per node. A row or column divides its children along one axis; layers share a box. Set gap, pad (one number or a vertical and horizontal pair), fill, radius and line on the container. Use width and height to reserve points and grow to share remaining space. Show accepts a condition or a list of conditions, all required. Use a binding name, !name, name=value or name!=value.

Text accepts bindings in braces. Icons use native symbols; [Icons](ICONS.md) has the package that redraws the built-in ones. A picture can only use `{row.image}`, in Clipboard, Emoji, GIFs, Windows and Processes. A button in a list works on the selected row; show it with `"show":"row.selected"`. Buttons name actions, not commands or code. The launcher rechecks the native menu at activation, and the native confirmation still handles dangerous actions. Mark one of them with `"main":true`: it is lit, and the others are words until the pointer is on them. Use keys to show the shortcut without a caption. Rows show the selection and the hover by themselves. Figures have equal width except in `{row.title}`. A long name is cut in the middle where the built-in page does it. In File tools, `{row.line}` is the line number, found words are marked in `{row.detail}` and `{row.title}`, and `{row.keys}` draws the keys of a suggestion. A list repeats its item tree with a height in points and up to eight columns. A piece uses its short name, e.g. `{"piece":"preview"}`. Its native content is clipped, not scaled.

## Offscreen flow

Use a new temporary HOME and SWITCHBLADE_HOME for each sample. Do not use a real profile. For each of the three packages:

1. Run `keystack ext test plugins/<slug>`. Copy the folder under `$SWITCHBLADE_HOME/config/extensions/` and run `keystack ext approve <slug>`. Inspect the digest first when using noninteractive approval.
2. Write the single matching screen choice under `[parts]` in `$SWITCHBLADE_HOME/config/settings.toml`. Start `keystack --demo --headless-daemon --socket <private-socket> --dark`. Use `keystack ctl --socket <private-socket> mode clipboard` for the two Clipboard designs.
3. Use `ctl --socket <private-socket> inspect` to look for `design:` elements. Take a `screenshot <absolute.png>`. Expect a two-column list and the native Pin or Unpin action before Paste in Clip cards, a hint above the list in One button, and right-aligned details in Quiet launcher.
4. Run `keystack ext revoke <slug>`. Check that no design elements remain after the next settings refresh. Take a second screenshot, then use `ctl --socket <private-socket> quit`. Compare the second picture with a clean `--demo --headless-mode <mode> --dark --headless-render <absolute.png>` render. Repeat with `--light`.
