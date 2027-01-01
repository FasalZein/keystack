# Extensions

Keystack extensions are plain `switchblade.toml` manifests (Tier 0: no store, no custom views).
A pack contributes commands to Root search and can open a URL, run a direct `argv` program or
a short AppleScript, or send an [AI prompt](#ai-commands). For sandboxed WebAssembly plugins
(`schema = 2`), see [PLUGINS.md](PLUGINS.md).

## One description (schema 3)

The shortest way to write one: [An extension in ten lines](RECIPES.md) (`run = "recipe.txt"`).

New extensions are written with `schema = 3`. Schema 1 and 2 (the rest of this page and
[PLUGINS.md](PLUGINS.md)) are still read, for good; Keystack reads schema 3 through the same reader.

```toml
schema = 3
slug = "crates"
title = "Crates"
version = "1.0.0"
run = "plugin.wasm"        # or main.ts; leave it out when there is no code

[needs]                    # the same rights as [capabilities]
internet = ["crates.io"]   # was http
clipboard = "write"
notices = true             # was notify; programs, selection, background, ask_ai ... as before
folders = [{ path = "~/Notes", may = "read" }]   # see "Folders"
apps = ["Music"]           # macOS only, see "Apps"

[[settings]]
name = "token"
type = "password"
sites = ["crates.io"]
required = true            # asked in the launcher before the first run while empty
help_url = "https://crates.io/settings/tokens"   # "Get it at crates.io"

[[commands]]
name = "search"
title = "Search Crates"

[[places]]                 # a screen (replaced, or mode = "wrap") or any other place (added to)
at = "snippet.row.actions"
command = "search"
```

- No `abi` and no `features`: the level follows from `[needs]` and `[[places]]`.
- A command placed in Keystack gets rows from your own data, so it can never contact a site. A command of the
  same package without a place can: `internet` beside `[[places]]` needs one, which starts from search as usual.
  When the placed command asks a site anyway, the answer is `Denied`: "the place clipboard.row.actions gives this
  command your own data, so it cannot contact a site".
  A command that only draws in its place (a screen, a group, the footer) gets nothing else either, whatever `[needs]` says.
- A command without a place is an ordinary command. Beside a place it shows a view (`mode = "view"`) or, in
  a `.wasm` module, runs without one (`"no-view"`), and cannot open an address (`url`), run a program (`argv`), AppleScript or a
  prompt: Keystack fills in `{clipboard}` and `{selection}` there itself, around the rights of the package. Nor can it
  answer in the search list (`root.answer`, or `mode = "inline"` as it was written before) or take `[[commands.arguments]]`. The refusal names the command and the
  reason; put such a command in a second extension.
- A package with a script has one command; with a footer or a group of commands (`root.footer`, `root.groups`) it can have
  more, each placed or ordinary. The script reads which one runs in `action`: it holds the command's name at the start,
  while the person types and after going back. A chosen action or an answered question puts its own id there, so name
  those differently per command (`find.copy`). When a form is sent `action` is empty: tell it by the names of its fields.
  A recipe has one ordinary command, and its block comes first.
- Four places start the extension by themselves and hand it none of your rows, so they are no part of the rules above.
  They need `run` = a `.wasm` module:

  | `at` | Runs | Is handed | May use | Takes |
  |---|---|---|---|---|
  | `app.shown` | when the panel shows | nothing | `store` only, never the internet | nothing else |
  | `app.hidden` | when the panel hides | nothing | `store` only, never the internet | nothing else |
  | `root.widget` | while the panel shows, every `refresh_s` | nothing | what `[needs]` says, the internet too | `name`, `title`, `refresh_s` (60 or more) |
  | `root.answer` | while you type in search | the words you type | what `[needs]` says, the internet too; the right says where your words can go | `command` |

  `app.shown` and `app.hidden` need no `background` right, and run with a smaller limit than a command
  ([PLUGINS.md](PLUGINS.md#panel-events-appshown-and-apphidden)). `root.widget` and `root.answer` cannot stand in one package with a
  place that gives its command your own rows, or with any other place than these four: they may use the internet and share the package's data, so a row could leave.
  The older forms `[hooks]`, `[[widgets]]` and `mode = "inline"` are still read, in schema 2 and 3, and mean exactly the same;
  `keystack ext upgrade FOLDER` writes the places. A rewritten file is a new version, so the person is asked once again.
- Other needs are refused for the whole package with `[[places]]`. One refusal names every place, what it gives its command (in the words of its right) and every reason:
  `internet` without such a command, `store`, `secrets`, `selection`, `open`, reading the clipboard, running by itself,
  level-one needs or settings outside a Settings page place, and a missing or second run file.
- Looks stand together and beside commands, placed or not: `[theme]` (with `[other_theme]`), `[strings]`,
  `[keys]`, `[[units]]` and `[[designs]]`, each checked as in a looks-only package. A look never changes
  the level. A looks-only package needs nothing under `[needs]`, `[[settings]]` or `[[places]]` and holds
  only commands that open an address; with a command that runs a program, AppleScript or a prompt it is a
  normal package, and the list names it by that. `[[designs]]` draw only once this version is allowed.
- Every right is shown in plain words from one list, strongest first, at install, approval and update.
- `required = true` on any setting but a checkbox or dropdown: a command whose required setting is empty
  first opens a form for it in the launcher ("Needed before the first run. Keystack keeps it for later runs.").
  Return saves it and the command goes on; Escape saves nothing. Refused on a checkbox, a dropdown and place settings.
- Folders: `folders = [{ path = "~/Notes", may = "read" }]`, at most 8. `may` is `read` (list and read), `save`
  (add new files, never read or replace) or `change` (read, add and replace). `path = "{notes}"` is the folder the
  person chose in a setting `notes` of `type = "folder"` without a default. Keystack opens the files; the extension
  never gets a handle. Refused: a whole home, hidden folders, `Library`, `AppData`, `Applications`, `bin`,
  Keystack's own data and every link. This holds on other disks too, and for a copy of a home or a `Library` under
  another name, which is known by what lies in it. A part of a `Library` is known by two of its folders; words a
  project may use too (`mail`, `messages`, `containers`, `safari`, `webkit`, `photos`) count half. Never read: files that hold keys by their name (`id_*`, `.key`,
  `.pem`, `.p12`, `.pfx`, `.p8`, `.jks`, `.asc`, `.ovpn`, password databases; so no Keynote `.key` files either).
  Never written: these, and files that start or install programs by their ending (`.command`, `.exe`, `.pkg`,
  `.mpkg`, `.dmg`, `.py` and more). Other files a person runs later, such as a `Makefile` or a web page, can be
  changed: ask for `change` only where you need it. The person reads a fixed path letter by letter, so names with
  unusual spaces, two spaces in a row or the usual invisible characters are refused. Joiners and variation signs
  that emoji names need are accepted, so such a name can hold a character nobody sees. Writing works only on the person's key or click. A slow disk holds nothing: the answer comes later. See [PLUGINS.md](PLUGINS.md#launcher-requests-level-1) for the calls.
- Apps (macOS): `apps = ["Music"]`, at most 4 names, as each app is called on disk. The extension may send AppleScript
  to these apps and to nothing else, only on the person's key or click. When the person reviews the version, Keystack
  looks once in `/System/Applications`, `/Applications`, their `Utilities` and `/System/Library/CoreServices`, and
  pins the app's id, signature and path; they are checked again before each script. Unsigned apps are refused.
  **Not available yet:** until this was tried with a real app, Keystack does not offer the commands of such an
  extension on macOS either, and its page says so. On Windows and Linux they are not offered at all.
  Every app is shown with "it can do everything you can do on this Mac", because many apps run scripts, programs or
  web pages for the asker or save files anywhere. Only these apps of Apple have a milder sentence: TV and Podcasts
  ("everything that app offers to scripts"), Notes, Calendar, Reminders and Contacts ("it can read and change
  everything in it") and Photos (your pictures, and copies of them as files). It counts only for the app Apple signed:
  another app with that name is refused, and so is one whose list of commands runs scripts or cannot be read.
  VoiceOver works every other app for the person and is never allowed.
- Tools: `tools = ["git"]`, at most 8 names. When the person reviews the version, Keystack looks once in fixed places
  (`/usr/bin`, `/bin`, `/usr/local/bin`, `/opt/homebrew/bin` and the Command Line Tools; on Windows System32, Git and
  GitHub CLI), shows the full path and pins its SHA-256, which is checked again before each start. A changed or moved
  tool needs a new approval. Runs as you. It can do everything you can do on this Mac, also change or delete files.
  There is no sandbox and no limit on the arguments: `git`, for one, runs any command it is told to. Shells and
  interpreters are refused by name; that list does not make any other tool harmless. A tool in a folder other users
  may write is refused; Homebrew's folders, which the admin group may write, are accepted.
- Devices and services: `talk = ["ws://localhost:4455", "tls://{server}:465"]`, at most 8. `ws` and `wss` are a
  WebSocket, `tcp` and `tls` lines of text. Small letters, always with a port. `{server}` is a text setting of the whole
  package without a default: the person types the name or number. `wss` and `tls` are encrypted (on Windows built, but not tried on a real machine yet); `ws` and `tcp` reach only
  this computer (`localhost`) and numbers in the local network, never a name. See [PLUGINS.md](PLUGINS.md#talking-to-a-device-or-a-service).
- `help_url` (optional): one `https://` address of at most 300 bytes where the person gets the value. The form and
  the password row show one line "Get it at <site>" and open the page only on the person's own press or ⌘O
  (Ctrl+O). Anything else is refused at install. Descriptions without these keys stay valid.
- A password row on the extension's page says Set or Not set, never the value or its length, with Change and
  Forget (asked first, on ⌘Return only), and who reads it: the sites named in `sites`, else the extension.
- An older Keystack refuses schema 3 with: `unsupported schema = 3 (expected schema = 1 or 2)`.

## Discovery

| Location | Notes |
| --- | --- |
| `~/.switchblade-studio/config/extensions/<slug>/switchblade.toml` | one pack per folder |
| `~/.switchblade-studio/config/providers.d/*.toml` | provider manifests |
| `/Library/Application Support/Switchblade/providers.d/*.toml` (macOS) or `/usr/share/switchblade/providers.d/*.toml` (Linux) | system-wide providers |
| `<App>.app/Contents/Resources/switchblade.toml` (macOS) | shipped with an installed app |
| `<app>.desktop.switchblade.toml` (Linux) | next to an installed app's `.desktop` file |

A `manifest.toml` also loads from `~/.switchblade-studio/config/extensions/<slug>/` when no
`switchblade.toml` loads from that folder, and `providers.d` accepts any `*.toml` file name. An app
manifest must use the exact file name above.

## Approval

Nothing a package runs starts before the person approved this exact version: with the answer that installs it from Find, or in Settings, Extensions.
An approval pins the manifest bytes and, for code, the module bytes; any edit asks again.

- WebAssembly and TypeScript packages of every feature level need approval before any command,
  search row, widget, hook, background run or reload starts their code.
- Text packages from `extensions/` or `providers.d` need approval of their manifest when a command
  runs a program (`argv`), AppleScript or an AI `prompt`, or opens a `url` that contains
  `{selection}` or `{clipboard}`. A plain `url` needs none. Return on a command that waits for
  approval opens Settings, Extensions, where the package says "Needs approval".
- Packages bundled with the app and manifests shipped inside an installed app bundle stay trusted.
- The scripts folder (`~/.switchblade-studio/config/scripts`) holds the person's own programs, not
  extensions: its scripts run as he wrote them, without an approval step.
- `--demo` sessions run only made-up data and are not gated. A package copied into a demo home
  runs unapproved only because the whole session is `--demo`; a live launcher always asks.
- `keystack ext dev`, run in a terminal, allows each build it publishes from its source folder while
  it runs, when the version it replaced was approved and the new rights are no wider. A first
  version or wider rights still need `keystack ext approve` or Settings.
- Approval records saved before this change stay valid while the package text is unchanged.
- Approval is read again when a command starts and when the catalog reloads (summon, app scan),
  never per key press or frame. A running copy whose files changed or whose approval was taken
  back is closed with its requests and rows at that check.

## Speedtest (macOS)

Enable **Speedtest** in Settings › Extensions, then search for **Run Speedtest**. The built-in
command prefers `/usr/bin/networkQuality`. On macOS it checks option support with help
only, then reads `--json` progress and final events or the older tool’s terminal redraws
and summary. If the Apple tool is absent, it runs a bare `speedtest` from the extension
search path (Ookla or Python speedtest-cli). Review any CLI terms in Terminal first.
If neither executable is available, the command stays hidden. The test uses internet
bandwidth and has a two-minute host deadline.

Download, upload and idle latency appear as the tool reports them. The count reflects
readings available, not time remaining. Some tools report idle latency only at the end.
Missing final measurements are marked unavailable. Apple may report the client network
(ASN) and an endpoint hostname; otherwise the panel identifies Apple as the test provider.
Ookla and speedtest-cli can report the ISP, server operator and server city. Keystack
doesn't infer a city, display IP addresses or contact a separate lookup service.

Use ⌘R to run again, ⌘C to copy only the displayed measurements,
⌘K for actions or Esc to return to search. Hiding the launcher keeps the result. Leaving
during a test lets it finish in the background; reopening the command while it runs rejoins it.

## Manifest

```toml
schema = 1
slug = "demo-pack"
title = "Demo Pack"
icon = "puzzlepiece.extension.fill"
tint = "accent"

[[commands]]
name = "open-site"
title = "Open Demo Site"
icon = "globe"
tint = "blue"
url = "https://example.com/?q={arg}"
arg = "Search query"
```

- `schema = 1` is required; `slug` matches `[a-z0-9][a-z0-9_-]*`.
- Each `[[commands]]` needs `name` and `title`, plus exactly one target: `url` (RFC-3986
  placeholders `{arg}`, `{query}`, `{selection}`, `{clipboard}`), `argv` (direct arguments, never a
  shell string), `applescript`, or `prompt` (see [AI commands](#ai-commands)).
- A command that expands `{arg}` / `{query}` (or a named `{<name>}`) **must declare its argument**,
  or the placeholder expands to an empty string and pressing `↵` never prompts for it.
  `arg = "Search query"` is shorthand for a single argument named `arg` with that placeholder;
  the explicit form gives it a name, placeholder, and optionality:

  ```toml
  [[commands]]
  name = "search-site"
  title = "Search Demo Site"
  url = "https://example.com/?q={q}"

  [[commands.arguments]]
  name = "q"
  placeholder = "Search query"
  optional = false
  ```

  `{arg}`, `{query}`, and `{<name>}` all expand the typed text, a command declares at most one
  argument, and a required one (`optional = false`) opens the argument prompt on `↵` / `⇥`.
  `optional = true` lets `↵` run immediately; in `argv`, a standalone `{arg}` element becomes its own
  argument, and an empty optional argument drops that element plus a directly preceding `--flag`.
  `{selection}` and `{clipboard}` need no declaration.
- `icon` (root and per command) and `symbol` are aliases. A command icon overrides the pack icon,
  and omitting both falls back to `puzzlepiece.extension.fill`. When Keystack finds the app,
  Settings › Extensions shows its icon on the pack even when switched off. Command rows in Root
  and Settings badge that icon with the command symbol. Root omits the right-hand pack name
  when it shows the app icon. Without an app icon, the symbol fills the tile and the pack name
  stays visible. You can search by pack name either way.
  Use `icon = "ember.ports"` for the smoked plug tile and `tint` to recolour it. A matching SF Symbol name also picks a tile automatically. See the [drawings by name](../assets/ember/README.md) or run `keystack ext icons`. Other names use the system symbol or a [Linux fallback](#icons-on-linux).
- `tint` accepts `accent`, `green`, `amber`, `red`, `blue`, `purple`, `teal`, or `gray`.
- `[capabilities]` declares `exec`, `network`, `clipboard_write`, and `sensitive`; none is required
  for a URL-only pack. `exec`, `network`, and `clipboard_write` are advisory for now.
  `sensitive = true` is enforced: the pack's commands are kept out of launch and query history and
  get no frecency boost in ranking, and a manifest shipped with an installed app loads only if that
  app passes code-signature and quarantine verification, even when the pack only opens URLs. The same
  check applies to any app-shipped manifest with `argv`, `applescript` or `prompt` commands.

## AI commands

A `prompt` target sends text to the OpenCode server Ask AI uses. To add a personal command,
open **Settings › Extensions › Extensions Folder**, create `writing/switchblade.toml`, and save:

```toml
schema = 1
slug = "writing"
title = "Writing"

[[commands]]
name = "polish"
title = "Polish Text"
mode = "paste"            # replace the selection; "result" shows the answer in the Ask AI view
input = "selection"       # or "clipboard" / "none"; inferred from {selection} / {clipboard} when omitted
# model = "provider/model"   # optional provider/model[#variant]
prompt = "Polish this text. Reply with only the revised text.\n\n{selection}"
```

Summon Keystack again and search for **Polish Text**, **Writing** or **AI Commands**.
Use **⌘K › Configure Hotkey** on the result, then **Settings › Hotkeys** to change it.
Existing packs need no edits. Keep your slug and command name stable: shortcuts and aliases
still refer to `ext:writing/polish`. Use a unique slug; `ai` replaces the built-ins.

**Settings › Extensions › AI Commands** lists personal prompts alongside the built-ins.
The **Built-in commands** switch only controls the built-in pack. A personal prompt still
obeys its own switch and its original pack's switch. If that pack is off, turn it back on
to see its commands with their previous settings. In a mixed pack, other commands stay
under the original name. App and provider integrations keep their own groups.

- Placeholders: `{selection}`, `{clipboard}`, `{date}` (local `YYYY-MM-DD`), and the declared argument
  (`{arg}`, `{query}`, `{<name>}`). Expansion is one pass, so selected text is never expanded again.
  A command that reads the selection or clipboard without naming it gets that text after the prompt.
- `mode = "paste"` pastes the answer over the selection; any other mode (`result`, the default) opens
  it in the Ask AI view with Paste (↵), Copy (⌘⇧C) and Continue in Chat (⇥). `silent` is rejected.
- With `input = "selection"` and nothing selected, the command shows "Select some text first" and
  sends nothing. From a global hotkey the panel stays hidden: the selection is read through
  Accessibility at run time. Paste commands run quietly. On macOS, Keystack checks the focused
  editor, selected text and available range again before replacing anything. If the target changed
  or pasting isn't allowed, a toast tells you when the answer was copied instead. Secure fields
  and password managers are excluded.
- On macOS the palette and hotkeys use the same live Accessibility read for both built-in and
  custom prompts. Running a selection command from the palette gives the editor keyboard focus
  back before reading. See [When a selection can't be read](#when-a-selection-cant-be-read) if that fails.
  Slack and Chromium browsers may take a couple of seconds to expose their
  editor on the first run. Keystack reads only the selection (including rich text, exact
  selected ranges and verified web text markers). It never presses Copy or uses clipboard
  history to fill in missing text. If the app doesn't expose a selection, select the text in
  another editor. Use one continuous selection of at most 16 KiB of UTF-8.
- A command's explicit `model` wins. Otherwise Keystack uses **Settings › OpenCode › Default AI
  Command Model**. With no saved default, the built-in AI pack, file-backed packs,
  and Translate all fall back to the OpenCode server default.
- Each run creates its own session with that model and a session permission rule denying
  every tool (`{ action: "*", resource: "*", effect: "deny" }`), so answers are plain text with no
  side effects. The prompt endpoint itself takes neither a model nor tool settings; both ride on
  session create. The session is deleted when the run ends, unless the user presses Continue in Chat,
  which switches to Ask AI's read-only rules; Open in OpenCode lifts session rules so the agent gets its normal tools.
  Retrying a failed result resends the expanded prompt with its model, not the command title.
- The built-in `ai` pack (Fix Grammar, Make Shorter, Explain) loads without an installed app.
  AI commands that read the selection also lead Root's
  results while text is selected.

### When a selection can't be read

If an AI command misses your selection on a Mac, run this in Terminal afterwards. It prints the last
selection failure from the past 15 minutes, without app names, window names or text:

```sh
/usr/bin/log show --last 15m --style compact --predicate 'subsystem == "com.anomaly.switchblade" AND category == "ai-selection"' | sed -n 's/^.*\(ai-selection launch=[a-z]* stage=[a-z-]* result=[0-9]*\)$/\1/p' | tail -1
```

`stage` is the step that failed, and `launch=paste` means it was the check made just before pasting
the answer. Results: 0 unavailable, 4 secure field, 5 no permission, 6 timeout, 7 no focus,
8 unsupported, 9 changed, 10 incomplete, 11 too large. An ordinary empty selection prints nothing.

### Default model

Search for **Set Default AI Command Model**, or open **Settings › OpenCode**. Type or paste
a `provider/model` with an optional `#variant`, then press Return to save. Esc cancels. Use Reset
to remove the saved default. A blank field won't clear it.

```sh
keystack ai-model get
keystack ai-model set 'provider/model#variant'
keystack ai-model reset
```

The CLI updates the running instance, or saves the setting offline if the app is closed. The
JSON response shows `configured` (empty after reset), `builtin_model` and `file_pack_model` for
commands without an explicit model. Keystack checks the ID format locally; availability
depends on your OpenCode server.

Unknown icon names do **not** fail loading: `keystack ext validate` prints a
`warning: <line>:ext.manifest.unknown_icon: ...` line (or a `warnings` array with `--json`) and
still exits `0`. Misspelled keys and missing targets remain hard errors.

## CLI

See [Authoring an extension](EXTENSION-AUTHORING.md) for project templates, offline test fixtures, polling reload and reviewed updates.

```sh
keystack ext icons                 # every built-in icon name, one per line
keystack ext icons --json          # {"ok":true,"data":{"count":274,"icons":[...]}}
keystack ext validate ~/.switchblade-studio/config/extensions/demo-pack
keystack ext validate ./switchblade.toml --json
keystack ext list               # discovered packs and commands
keystack ext list --demo --json # synthetic packs for demos and tests
```

## Icons on Linux

The smoked tiles use the same images on all three platforms. For fallback symbols, macOS uses SF Symbols. Linux has no SF Symbols, so Keystack draws icons
from a smaller built-in vector set and picks the drawing by matching part of the name. A catalog
name therefore always validates, yet on Linux it can look different from macOS:

- **Generic placeholder.** A name with no Linux drawing shows a rounded square with a centre dot.
  50 of the 230 catalog names (about 22%) have no Linux drawing, including
  `puzzlepiece.extension.fill`, `wifi`, `keyboard`, and `photo`.
  The default `puzzlepiece.extension.fill` has a smoked tile, so it uses this placeholder only when the tile is unavailable.
- **Shared drawings.** Names in one family often share a drawing: `.fill`, `.circle`, `.square`,
  and badge variants usually draw the base glyph. Among weather icons, `sun.*`, `moon.*`, and
  `cloud.*` with sun, rain, snow, bolt, or fog have distinct drawings, while `cloud.moon.fill`
  draws the same plain cloud as `cloud.fill`, `cloud.drizzle.fill`, `cloud.heavyrain.fill`,
  `cloud.rain.fill`, and `cloud.sleet.fill` share the rain cloud, and `moon.stars.fill` and
  `moon.zzz.fill` share the filled crescent with `moon.fill`.
- **Mismatched drawings.** A few names match another family by substring and draw that glyph
  instead, for example `shippingbox` (pin), `dock.rectangle` (document), and
  `wand.and.stars` (star).

If a pack should look right on Linux, set an explicit `icon` from the names that have their own
matching drawing there:

`app.badge` · `arrow.2.squarepath` · `arrow.right` · `arrow.up.right` · `backward.fill` · `book` ·
`bubble.left` · `calendar` · `checkmark` · `checkmark.circle` ·
`chevron.left.forwardslash.chevron.right` · `clock` · `cloud.fill` · `command` · `cpu` ·
`doc.on.clipboard` · `doc.on.doc` · `doc.text` · `equal` · `exclamationmark.triangle.fill` · `eye` ·
`face.smiling` · `folder` · `forward.fill` · `gearshape` · `globe` · `heart` · `link` · `lock.fill` ·
`macwindow` · `magnifyingglass` · `music.note` · `pause.fill` · `person.crop.circle.fill` · `pin` ·
`play.circle.fill` · `play.fill` · `plus.circle` · `slider.horizontal.3` · `speaker.slash.fill` ·
`speaker.wave.2.fill` · `square.grid.2x2` · `star` · `terminal` · `textformat` · `timer` · `trash` ·
`video.fill` · `xmark`

## Built-in icon names

The 230 names below are built-in SF Symbols from Keystack's own UI (a curated list, not every
symbol the app draws), alphabetically sorted. macOS
renders all of them; see [Icons on Linux](#icons-on-linux) for what Linux draws.

`accessibility` · `airplayaudio` · `airpodspro` · `app.badge`
`app.badge.checkmark` · `arrow.2.squarepath` · `arrow.clockwise` · `arrow.clockwise.circle`
`arrow.counterclockwise` · `arrow.counterclockwise.circle` · `arrow.down.circle` · `arrow.down.circle.fill`
`arrow.down.doc` · `arrow.down.to.line` · `arrow.left` · `arrow.left.and.right`
`arrow.left.arrow.right` · `arrow.right` · `arrow.right.circle.fill` · `arrow.triangle.2.circlepath` · `arrow.triangle.branch`
`arrow.up.and.down.circle` · `arrow.up.and.down.text.horizontal` · `arrow.up.forward.app` · `arrow.up.right`
`arrow.up.right.square` · `backward.end.fill` · `backward.fill` · `battery.100`
`bell.badge.fill` · `bolt.fill` · `bolt.slash.fill` · `book`
`book.closed` · `book.closed.fill` · `bookmark.fill` · `bubble.left`
`bubble.left.and.text.bubble.right` · `bubble.left.fill` · `cable.connector` · `calendar`
`camera` · `camera.fill` · `camera.viewfinder` · `character.cursor.ibeam`
`chart.line.uptrend.xyaxis` · `checkmark` · `checkmark.circle` · `checkmark.circle.fill`
`checkmark.seal.fill` · `checkmark.shield.fill` · `chevron.left` · `chevron.left.forwardslash.chevron.right`
`chevron.right` · `circle.fill` · `circle.lefthalf.filled` · `clock`
`clock.arrow.circlepath` · `clock.badge.checkmark` · `clock.fill` · `cloud.bolt.rain.fill`
`cloud.drizzle.fill` · `cloud.fill` · `cloud.fog.fill` · `cloud.heavyrain.fill`
`cloud.moon.fill` · `cloud.rain.fill` · `cloud.sleet.fill` · `cloud.snow.fill`
`cloud.sun` · `cloud.sun.fill` · `command` · `command.square`
`computermouse.fill` · `cpu` · `cpu.fill` · `curlybraces`
`display` · `doc.on.clipboard` · `doc.on.clipboard.fill` · `doc.on.doc`
`doc.text` · `doc.text.magnifyingglass` · `dock.rectangle` · `dot.radiowaves.left.and.right`
`equal` · `exclamationmark.circle.fill` · `exclamationmark.triangle.fill` · `externaldrive.badge.checkmark`
`eye` · `eye.fill` · `eye.slash` · `eye.slash.circle`
`eyedropper.halffull` · `face.smiling` · `face.smiling.inverse` · `folder`
`folder.badge.gearshape` · `folder.fill` · `forward.end.fill` · `forward.fill`
`gear` · `gearshape` · `gearshape.fill` · `globe`
`hand.point.up.left.fill` · `hand.raised.fill` · `hand.raised.slash` · `hand.wave.fill`
`headphones` · `heart` · `hourglass` · `internaldrive.fill`
`key` · `key.fill` · `keyboard` · `keyboard.badge.eye`
`link` · `link.badge.plus` · `list.bullet` · `location.fill`
`lock.fill` · `lock.shield` · `lock.shield.fill` · `macwindow`
`macwindow.on.rectangle` · `magnifyingglass` · `map` · `menubar.rectangle`
`mic.fill` · `minus.circle` · `minus.rectangle` · `moon.fill`
`moon.stars.fill` · `moon.zzz.fill` · `music.note` · `network` · `newspaper`
`number` · `number.square` · `paintbrush.fill` · `paintpalette`
`paintpalette.fill` · `pause.fill` · `pencil` · `person.2.crop.square.stack.fill`
`person.2.fill` · `person.crop.circle.fill` · `photo` · `photo.fill`
`pin` · `pin.fill` · `pin.slash` · `play.circle.fill`
`play.fill` · `play.rectangle` · `playpause.fill` · `plus`
`plus.bubble` · `plus.circle` · `plus.circle.fill` · `power`
`printer.fill` · `puzzlepiece.extension.fill` · `qrcode.viewfinder` · `questionmark.bubble`
`quote.bubble` · `record.circle` · `rectangle.dashed` · `rectangle.dashed.badge.record`
`rectangle.expand.vertical` · `rectangle.stack.badge.minus` · `return` · `safari`
`scissors` · `server.rack` · `shippingbox` · `slider.horizontal.3`
`speaker.minus` · `speaker.minus.fill` · `speaker.plus` · `speaker.plus.fill`
`speaker.slash` · `speaker.slash.fill` · `speaker.wave.1.fill` · `speaker.wave.2`
`speaker.wave.2.fill` · `speaker.wave.3.fill` · `square.and.arrow.down` · `square.and.pencil`
`square.grid.2x2` · `square.grid.2x2.fill` · `square.stack.3d.up` · `square.stack.3d.up.fill`
`star` · `star.fill` · `stop.circle` · `stop.circle.fill`
`sun.max.fill` · `terminal` · `terminal.fill` · `text.badge.xmark`
`text.cursor` · `text.insert` · `text.line.first.and.arrowtriangle.forward` · `text.quote`
`text.viewfinder` · `textformat` · `textformat.size` · `textformat.size.larger`
`textformat.size.smaller` · `thermometer.medium` · `timer` · `touchid`
`trash` · `trash.fill` · `tray.full` · `video.fill`
`video.slash` · `video.slash.fill` · `viewfinder` · `wand.and.stars`
`waveform` · `waveform.circle` · `wifi` · `wrench.and.screwdriver`
`xmark` · `xmark.bin` · `xmark.circle` · `xmark.square`
