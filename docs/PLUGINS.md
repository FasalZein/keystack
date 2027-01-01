# WebAssembly Plugins (`schema = 2`)

[Change one part](CHANGE_THIS.md) with `keystack ext create <slug> --part <id>` and test it offline.

For feature level 2, see [calculator units](CALCULATOR_UNITS.md), [snippet placeholders](SNIPPET_PLACEHOLDERS.md), [key presets and translations](TEXTS.md), [actions on built-in rows](ROW_ACTIONS.md), [launcher places](PLACES.md), [clipboard transforms](CLIP_TRANSFORMS.md), [assistant tools](ASSISTANT_TOOLS.md) and [replacing or wrapping a screen](REPLACE_SCREENS.md).

Keystack runs sandboxed WebAssembly 2.0 plugins written in Blood (or any language targeting the
`plugin_abi = 1` CBOR ABI) inside an embedded, pure-Blood, fuel-metered interpreter (`libs/bwasm/`) with no JIT and
no WebView. One `plugin.wasm` runs on macOS, Linux, and Windows.

Tier 0 `schema = 1` manifests (`url`, `argv`, `applescript`, `prompt`) continue to work unchanged;
see [EXTENSIONS.md](EXTENSIONS.md).

## Quick start

Scaffold a new plugin, build it, and install it with the `keystack ext` CLI:

```sh
keystack ext create hello-demo --template blood --dir ./plugins
bash scripts/build-plugin.sh ./plugins/hello-demo
keystack ext install ./plugins/hello-demo
```

Or build and install one of the four included example plugins (or a GitHub release carrying
`switchblade.toml` and its `.wasm` asset):

```sh
bash scripts/build-plugin.sh plugins/uuid
keystack ext install plugins/uuid
keystack ext install github:owner/repo          # latest release
keystack ext install github:owner/repo@v0.1.0   # pinned release tag
```

`ext install` strictly validates `switchblade.toml`, compiles the `.wasm` module under the host's
memory and engine limits without executing it, prints a permission summary (marking `http://` as
unencrypted), and prompts for confirmation in an interactive terminal. Pass `--yes`
(or `-y`) to approve non-interactively. On macOS, if `keystack` is not on your `PATH` (for
example after installing from the disk image or zip), run
`/Applications/Keystack.app/Contents/MacOS/keystack` instead.

A host name can reach public addresses only, even when its DNS answers change. To allow local
access, list `localhost` or the exact private IP address and port. Approval identifies these as
`this computer` or `your local network`. Extension requests never follow redirects or use proxies.

Building a plugin requires `wasm-ld` (LLD 22 or newer) alongside the pinned Blood toolchain
(`scripts/toolchain.sh`). Pass `-o <output.wasm>` to change the output path or `--dev` for a debug
build. End users
only need `switchblade.toml` and `plugin.wasm`.

Manage, validate, or inspect installed plugins:

```sh
keystack ext list
keystack ext validate plugins/uuid
keystack ext logs uuid
keystack ext remove uuid            # remove installed files, keep stored data
keystack ext remove uuid --purge    # also delete KV, secrets, and log files
```

Included examples under `plugins/`:

| Plugin | Commands | Demonstrates |
| --- | --- | --- |
| `plugins/coin-flip` | `flip` (`no-view`) | Minimal `pub fn run()` using `std.sys.Random`, `plugin.Clipboard`, `plugin.Notify` |
| `plugins/uuid` | `paste` (`no-view`), `generate` (`view`), `inline` (`inline`) | `std.Uuid.v4()`, gesture-gated paste, host-filtered list, inline Root search, `plugin.Store` |
| `plugins/hackernews` | `top` (`view`), widget `top-story` | Live `plugin.Http` search with cancel, `std.json`, split-pane list, Root widget card |
| `plugins/github` | `prs` (`view`) | Host-injected `Authorization` secret header, masked `FormField.Secret`, `Back` |

## Community plugins

Community plugins are maintained by third parties and are not reviewed or audited by Keystack.
Review a plugin's repository and the permission summary printed by `ext install` before approving
it (see [Current limits](#current-limits)).

| Plugin | Description | Install |
| --- | --- | --- |
| [No as a Service](https://github.com/matholamew/switchblade-no-as-a-service) | Get a random reason to say no. | `keystack ext install github:matholamew/switchblade-no-as-a-service` |
| [Unicode Symbols](https://github.com/bojanstef/switchblade-unicode) | Offline fuzzy search for all 40,510 Unicode 17.0 characters. | `keystack ext install github:bojanstef/switchblade-unicode` |

Browse more on GitHub under the [`switchblade-plugin`](https://github.com/topics/switchblade-plugin)
topic. To share a plugin, tag your repository with `switchblade-plugin`, or
[open an issue](https://github.com/FasalZein/keystack/issues) with the repository link and a
one-line description to list it here.

## Writing a plugin

Plugins depend only on `plugin` (`libs/plugin/`; no `ffi` block and no `@export` boilerplate). Time, randomness,
and logging use Blood's standard services directly (`std.sys.Clock`, `std.sys.Random`, `std.Log`);
launcher capabilities live in `plugin.Http`, `plugin.Clipboard`, `plugin.Store`, `plugin.Secrets`,
`plugin.Notify`, `plugin.Shell`, `plugin.Timer`, and `plugin.Budget`.

`scripts/build-plugin.sh` stages `libs/plugin/` and the guest runtime `plugins/wasm/`
(`plugin.wasm.Live`) and generates the WebAssembly ABI v1 entry shim automatically around one of
three shapes:

- **Instant command:** `pub fn run()` (or `pub fn run(ctx: plugin.InitContext)`)
- **Stateless search:** `pub fn search(query: str) -> plugin.View` (optional `pub fn on_action(id: str, item_id: str)`)
- **Stateful plugin:** `pub struct State`, `pub fn on(mut s: State, ev: plugin.Event)`, and `pub fn draw(s: State) -> plugin.View` (optional `pub fn init(ctx: plugin.InitContext) -> State`; when `init` is defined, it replaces the initial `Event.Launch` call to `on`, so read `trigger`, `selection`, and `now_ms` from `ctx` and run startup work inside `init`)

```blood
namespace coin_flip

pub fn run() needs { std.sys.Random, plugin.Clipboard, plugin.Notify } fails { std.os.Errno, plugin.Error } {
    let word = if std.rand.below(2)? == 0 { "Heads" } else { "Tails" }
    plugin.Clipboard.copy(word)?
    plugin.Notify.toast("Flipped $word (copied)")
}
```

## Manifest (`switchblade.toml`)

```toml
schema = 2
abi = 1
slug = "hackernews"
title = "Hacker News"
version = "0.1.0"
icon = "newspaper"
tint = "amber"
wasm = "plugin.wasm"

[budget]
memory_mb = 16              # 16..=64 (default 16)

[capabilities]
http = ["hn.algolia.com"]   # HTTPS exact host or single-label *.example.com; explicit http://host:port for LAN
clipboard = "write"         # "none" | "write" | "read_write"
store = false               # scoped ordered KV (4 MiB, atomic CAS)
secrets = false             # scoped private 0600 secret store + outbound HTTP header injection
notify = true               # attributed footer/HUD toasts
open = ["https://"]         # allowlisted outbound URL schemes (file:/javascript:/data: always blocked)
selection = false           # receive selected text on command launch
sensitive = false           # omit from launch history and frecency

[[commands]]
name = "top"
title = "Hacker News"
mode = "view"               # "view" | "no-view" | "inline" (schema 3: the place root.answer)
keywords = ["hn", "news"]

[[widgets]]                 # optional; schema 3 writes the place root.widget
name = "top-story"          # unique [a-z0-9][a-z0-9_-]*
title = "Hacker News"       # optional (defaults to pretty-printed name)
refresh_s = 300             # seconds between refreshes, minimum 60 (default 300)

[hooks]                     # optional; schema 3 writes the places app.shown and app.hidden
on_show = false             # receive Event.PanelShow { mode } once when the panel opens
on_hide = false             # receive Event.PanelHide { mode } once before the panel hides
```

### Optional feature level

`features = 1` at the root of a schema-2 manifest (with explicit `abi = 1` and
`wasm`) opts into the additions below. This is a level, not a bit mask. Omitting
it preserves the original contract. Unknown levels and unversioned uses of
new fields are errors, including during discovery.

Declare each setting once with a unique slug as its name. Omit `command` for
package scope. Text, file and folder start empty unless a default is set;
checkboxes default to false, dropdowns to the first option. A file or folder
value alone does not grant filesystem access. Passwords require `secrets = true`,
have no plaintext default and mark the package sensitive. As with every
secret, all code in the package shares this trust boundary. At level 1,
sensitive packages and packages with secret access have guest log and trap
messages withheld; process adapters should use `ScriptHost.diagnostic` too.

Example (after the root keys and capabilities):

```toml
[[settings]]
name = "sort"
type = "dropdown" # text, password, checkbox, dropdown, file, folder, app, browser, site, long
command = "top"
options = ["newest", "popular"]
default = "popular"
```

The host supplies a full snapshot in `InitContext.settings` and on
`Event.SettingsChanged` (checkbox values are the strings true and false).
Adapters: use `plugin.host.edit_setting` with separate host-owned preferences
and package secret stores, persist the edited store privately, supply
`TurnInput.preferences` on launch, and send `plugin.host.settings_event` using
the original trigger after a change. Process guests use `settings_for` at start.

### Apps, browsers, sites and long text

These types work in settings, in `[[commands.arguments]]` and, as `FormField.Choose` (scripts: `kind: "app"`), in
forms. An older launcher shows such a form field as plain text.

- `app`, `browser`: a menu of installed apps that takes typing. The value is the bundle id on macOS, else the path.
- `site`: one address. A pasted path is cut off; the value is scheme, host and port, such as
  `https://photos.example.org`. Without a scheme it is https.
- Apps the person hid from Keystack are not in the menu; one chosen before stays. Two apps of one name show their folder,
  or their file when they share it.
- `file`, `folder`: a full path (`~` is the home folder). The path alone gives no access to it.
- `long`: text of several lines (Shift Return).

A site from a setting may stand in the list of sites and below a password. Until it is entered it names no site;
another site makes the package ask for approval again, and a password bound to it counts as not set. A password is kept
for its site, so the site is always asked and saved first, whatever the order here, also when only the password is
`required`:

```toml
[needs]
internet = ["{server}"]

[[settings]]
name = "server"
type = "site"
required = true
```

### Questions before one action

`plugin.action("add", "Add", ask: [...form fields])` (scripts: `ask: Field[]`): the launcher asks with these fields
when the action is chosen and sends `Event.Answer { id, item_id, fields }` instead of `Action`. A script finds the
answers in `fields`, with `action` and `itemId` set. Escape goes back and sends nothing; no edit in a question sends a
`FieldChange`. What you draw meanwhile, a next page too, waits under the question. The answer is sent only if that row
still has that action with the same title, `ask`, `confirm` and `destructive`; else the person reads that the item is gone. An
action of a form may ask too: what was typed in the form stays. An action with `confirm` or `destructive` needs the
confirming key in the same form. In search rows, `ask` is not used: a plain
`Action` arrives there, as from an older launcher.

### A filter beside the search field

```toml
[[filters]]
command = "search"
name = "state"
options = ["All issues", "Open", "Closed"]
```

One per command, for lists and grids; Cmd T (Ctrl T) opens it. The choice comes as a setting of that name and stays
until Keystack quits. Scripts read `filters.state`, recipes `{filter:state}`; a script runs again after a choice.

### Long lists

A list with an action whose id is `more:VALUE` has another page. Near its end a WebAssembly extension gets
`EndReached` once and draws its whole, longer list; a script gets that action and returns the next rows only, as a
recipe does. A page is no user gesture. An action `more:VALUE` with `confirm`, `destructive` or `ask` is no page: it
waits for the person. A list grows to at most 512 rows.

### Passwords the extension uses but never sees

Add `sites` below a password setting and the extension never gets the value:

```toml
[capabilities]
secrets = true
http = ["api.github.com"]

[[settings]]
name = "token"
title = "Token"
type = "password"
sites = ["api.github.com"]
```

- `sites` holds 1 to 8 exact hosts (`host` or `host:port`), each also allowed by
  `http`. No wildcard. `http://` only for a literal address of this computer
  (`http://127.0.0.1:8080`). `sites` on any other kind of setting is an error.
- The setting reaches the extension as `"set"` or `""`. `SecretGet`,
  `SecretSet`, `SecretDelete` and `Save.now(secret = true, ...)` on keys below
  `setting/` are refused for such a package, in WebAssembly and in scripts.
- Write `{secret:token}` in a header value, a query value or the body. The
  launcher fills it in only when the request goes to one of the sites of that
  password, port included; one wrong site refuses the whole request.
  `{base64:demo:{secret:token}}` gives a Basic sign-in; base64 inside base64
  around a password is refused. In a JSON body the value
  is escaped as JSON, in a form body it is percent-encoded; any other body type
  with a placeholder is refused. Never in the host or path. An unknown, unset or
  unsited name gives `NotFound` and nothing is sent. The older
  `secret_header`/`secret_key` fields follow the same site check when they name
  such a setting (`setting/<command>/<name>`).
- While the package has a saved password with sites, every answer to it, from any
  site and for any request, loses each such password before the extension sees
  it: the plain value, its base64 (also inside a longer text, standard and
  url-safe, with or without padding, also broken into lines of any length by LF,
  CRLF or a JSON \n), percent codes in any case, + for a space,
  and JSON escapes (\uXXXX, \/). A request with a password cannot stream.
  Only the passwords themselves are searched for, never the text sent around
  them, and the search takes time in line with the answer's length.
- The launcher alone sets Accept-Encoding (identity) on every extension request;
  while a password is in use, a compressed answer is refused.
- Passwords for sites need at least 8 characters. The sites are saved beside the
  value: when an update names a site that was not saved with it, the password
  counts as not set and is asked again; the old one stays until a new one is saved.
- What this cannot stop: a named site that changes the password into another
  form (reversed, hashed, encrypted, split, or another encoding than those above)
  and sends it back. Name only sites you trust.
- The rights list says "Uses your password “Token” only at api.github.com and
  cannot read it", or "Can read your password “Token”" without sites.
- A password typed into a form field with `sites` (scripts, src/exthost/README.md)
  is not on the rights list: its sites are known only when the form is drawn, so
  the launcher's note under the field says who can read it. It never goes into the
  address (query values included, unlike a saved one) and is hidden in every
  answer to that extension until Keystack quits.

Level-1 commands may add several `[[commands.arguments]]` tables directly below
`[[commands]]`. Set a unique `name`, `type` (text, password, or dropdown),
`placeholder` and optionally `optional = true`. Dropdowns need `options`.
Adapters read `Grants.arguments` and supply the ordered name/value pairs in
`InitContext.arguments`. Omit optional values rather than concatenating values
into the legacy query; leave `Trigger.Command.arg` empty. Mask passwords, never
persist them, and validate via `plugin.valid_arguments` (automatic on WASM).

### Launcher requests (level 1)

`plugin.Extensions.call(request)` uses opcode 90. Each operation has a separate
`[capabilities]` flag, false by default. The embedding launcher implements
`plugin.host.Broker.call(request: plugin.Request) -> plugin.HostReply`;
use `spawn_with` / `send_event_with` or `dispatch_connected`. Stock offline
adapters deny requests and the test driver provides deterministic replies.
Say each entry of `Grants.rights` to the person in plain words before he approves (Keystack: `ext_rights`, src/extensions/ext_rights.blood).

- `programs = ["/usr/bin/printf"]`: `Run { program, args }` (gesture only) requests
  a direct spawn with an exact listed executable and separate argv. Use absolute
  paths (Windows: `C:/.../tool.exe`). Show the programs at install.
  The adapter must verify the resolved executable is the approved native program,
  refuse shell aliases/scripts and never construct a command line for a shell.
  Return `Ok` for accepted requests, never block the launcher waiting for exit.
- `tools = ["git"]` (schema 3): the same `Run`, with the name as `program`. Runs as you. It can do everything you
  can do on this Mac, also change or delete files.
- `notifications`: `Notification { message }` posts an attributed notification.
  It goes to the system after the turn, once what the turn saved is on disk; when that save fails, the
  person reads the failure instead. `Ok` means accepted, not shown.
- `ask_ai` and `start_command`: `AskAi { question }` and `StartCommand { name }` require
  a user gesture. Dispatch via the normal launcher paths (including confirmation,
  enabled-state and recursion checks); never re-enter the guest in the same turn.
- `search_ranked` and `search_fallback`: `Ranked { items }` and `Fallback { items }`
  replace this provider's ordered results for the active query. Each batch uses
  at most five sanitized ListItems. Ignore stale queries; use existing inline
  merge, caps and fallback visibility. The five requests above return `Ok` on acceptance.
- `pick`: `Pick { setting }` asks the launcher to present a trusted chooser for a
  declared file/folder setting on a gesture. Return `Ok` when queued. Only on
  acceptance set the setting to a nonzero opaque decimal handle and send a new
  settings snapshot. A default or guest-supplied value is **never** authority.
- `read_choice`: `ReadChoice { handle }` reads a selected file (`Bytes`) or lists
  a selected folder (`Entries` mapping names to decimal child handles). On each
  turn supply the current command name as `TurnInput.command_scope` and only live
  handles for this guest and scope in `approved_choices`. Resolve handles against
  the host's pinned selection, never a guest path. Do not follow links outside
  it. Drop handles on replacement/revocation/close, never reuse them, and enforce
  the existing 4 MiB payload limit before reading or enumerating.
- `folders` (schema 3): these calls return `Req(id)` at once and never wait for a disk. The answer comes as
  `Event.Answered { id, reply }`, with the reply named below. `host()` in a script waits for it and returns it.
  `FolderList { folder, path }` answers `Entries` (a name to `folder` or its size in
  bytes; at most 1,000 names, hidden ones counted, else `Quota`), `FolderRead` answers `Bytes` (just under 4 MiB), `FolderSave { folder, path, data }` adds a new
  file (`Conflict` when the name is taken) and `FolderChange` adds or replaces a whole file. Both writes need a
  gesture. `folder` is the path exactly as written under `[needs]`; `path` is inside it, with forward slashes.
  `NotFound` also means that no folder was chosen yet. Folders are not created and nothing is deleted.
  One turn may make 64 folder calls, one of them a list, and move 16 MiB, reads and writes counted together; the
  calls after that are not carried out and answer `RateLimited`. For a script one run is one turn.
  While the person is away (the panel is hidden or shows something else) a new call answers `RateLimited`, and the
  answer to an older one waits until the extension is shown again. A command without a screen may ask 256 times. At most 16 requests wait at once, HTTP counted. Read, change and write is one key press: an answer
  may still write a file for 10 seconds after the key or click it came from. After 15 seconds the answer is
  `Timeout`; it says whether the file may still be written. A closed or revoked extension gets no answer.
  `FolderChange` keeps the rights of the file it replaces and leaves the old file whole when it fails. `FolderSave`
  never replaces; on exFAT, pulling the disk out at that moment can leave a part of the new file. `Io` with "this
  disk cannot save that safely" means that nothing was changed.
- `apps` (schema 3, macOS, not available yet, see [EXTENSIONS.md](EXTENSIONS.md)): `AppScript { app, script }` returns `Req(id)`; `Event.Answered` brings `OptText` with what the
  script returned. `app` is the name as written under `[needs]`, `script` AppleScript of up to 32 KiB that tells that
  app. It needs a key or click of its own: an answer never counts as one. The script itself runs without a shell, files,
  clipboard, network, other apps and the list of running programs; what the app does for it is up to the app. It ends
  after 30 seconds, or when the person leaves the extension; a script that still waited then never starts. It may answer 64 KiB. One turn may
  ask 4 times. `Denied` with "macOS does not let Keystack control this app" means that the person refused the
  question of macOS. In a script: `host("extension", { kind: "appScript", app: "Music", script: "..." })`; a script ends
  after 8 seconds, so the first question of macOS can end it: the person then runs it again.
- `snippets_read`: `SnippetRead { keyword }` returns `OptText` (unexpanded snippet body).
- `snippets_add`: `SnippetAdd { keyword, name, content }` adds a new snippet on a
  user gesture. Return `Ok` only on save, `Conflict` instead of overwriting a keyword.

### Talking to a device or a service

With `talk` below `[needs]` (schema 3), send an `HttpRequest` with `method = "TALK"`, the address exactly as it is
written there as `url`, and the steps as JSON in `body`. A script calls `host("http", { url, method: "TALK", body })`.

```json
[{"hear": ""}, {"tell": "{\"op\":1}"}, {"hear": "\"op\":2"}]
```

- `tell` says one message, or one line. A line has no line break in it. A heard line ends with LF, CR LF or LF CR, and comes
  without it.
- `hear` waits for the next message or line. With a text it waits for the message that has it in it; for lines it
  gives all up to the first that begins with it, where `?` is any sign: `"??? "` for the last line of a mail server.
- The answer is `HttpDone` with a JSON list of what was heard. Its status tells how it went, and the header `talk` why:
  200 all steps done; 206 the list is shorter, because the other side fell silent or cut the line; 408 silent;
  206 with `other-line` when something whole came, but not what `hear` waited for: it is the last text of the list;
  413 a message above 64 KiB, or more than 256 KiB together; 495 the certificate is not trusted; 501 no encryption on
  this system; 502 cut, or nobody there. Half a message is never given.
- Each wait ends after 10 seconds, a whole talk after 60. The 8 seconds of a script stand still while it waits for a
  device, up to 60 seconds in one run. At most 32 steps.
- When the screen closes, the approval is taken back or Keystack quits, nothing more is told, also not what stood in the
  steps already. A WebAssembly extension that is only hidden gets `HttpDone` with an error once it is shown again.
- The line stays open for the next talk to the same address, until the screen closes or a minute after it was last
  used. One talk at a time on a line, four lines for each extension; otherwise `RateLimited`.
- `{secret:NAME}` works in `tell`, for a password whose `sites` name this address letter by letter. It must be encrypted
  or on this computer. The password is taken out of what is heard before `hear` looks at it, so a text that holds a
  part of it is never found. With a saved password a line is only given once it is sure that no password begins in it
  and goes on behind it: after a pause of 50 milliseconds, or once more text stands behind it than the password takes
  (at least 256 bytes). So each `hear` takes about 50 milliseconds longer, and a device that never pauses is heard late.
  With a saved password the line before a prompt such as `login: ` comes only when the line of the prompt itself ends.
  A device that shows a prompt such as `> ` after every answer never ends that line, so with a saved password its last
  answer is **not given at all**: the talk ends with 502 and `held`, and the line closes, so a sign-in on it is lost
  too. An empty `tell` does not help. End such a talk with the device's own goodbye, for example
  `{"tell": "exit"}, {"hear": ""}`: then the answer comes.
  What is still undecided when the wait ends is dropped, and `talk` says `held`, or `other-line, held` when something else
  was given. So that the last line of a short answer arrives, let `timeout_ms` reach well past the moment it comes (leave
  it out for the full minute): `hear` returns 50 milliseconds after the line, not at the end of that time. An extension
  without a password waits for nothing of this and loses nothing.
- Only an open command may talk: not a search row, a widget, a hook or a background run.
- A device in the local network with a certificate it made itself: the person is asked once and shown its SHA-256
  fingerprint. The answer is 495; after a yes the extension gets `Refresh` and talks again. From then on only that certificate
  will do. A changed one is refused until the person forgets the old one in the question that comes then.
- Text only. No `udp`.

### Background runs (level 1)

Declare `background = true` in capabilities, then one `[[background]]` per
subscription with `command = "refresh"` (a no-view command without required
arguments). Choose `every_s = 300` (minimum 60, as for widgets) **or** an `event`:
`clipboard_changed`, `app_started`, `wake`, or `changed` with `setting = "source"`
naming a file/folder setting. No event delivers clipboard or file contents.

The embedding launcher calls `plugin.background_triggers(grants, enabled, signal)`
on its existing clock and event loop. Pass consecutive monotonic seconds for a
tick; missed ticks coalesce. Poll only user-approved choices for changes (no
FSEvents). Filter disabled commands and start a new instance for each returned
`Schedule` trigger using normal fuel limits and `TurnInput.background_enabled`
(default false). Never substitute a user gesture. Stop dispatch when disabled.

### Colour-only packages (levels 1 and 2)

A standalone theme has root metadata (schema 2, abi 1, features 1, slug,
title and version) and a single `[theme]` table instead of code or capabilities.
Set `background`, `foreground` and `accent` to quoted `#RRGGBB` values. Both
foreground and accent must meet WCAG AA (4.5:1) on the background, using
the launcher's contrast calculator. Adapters read `Grants.palette`.

Keystack reserves red for destructive actions. A red accent is rejected,
not substituted. It adjusts lightness for readable text, controls and selected
rows, including More contrast. Try [Ultraviolet](../plugins/ultraviolet/switchblade.toml)
for a dark-only package. To supply a light and dark pair set `features = 2`
and add `[other_theme]` with the same three keys and an opposite background
(see [Estuary](../plugins/estuary/switchblade.toml)). Level 2 also accepts
[dedicated row action packages](ROW_ACTIONS.md). Neither level can mix a theme with code.

With `features = 2`, a color extension can suggest one optional integer
`glass_strength = 72` in `[theme]` for both appearances. This is the `theme.glass`
value, not permission to turn glass on. Only the selected, enabled color
package contributes. No matching package means the built-in mark (65).

On a supported Mac, turn on **Glass** in Appearance to use the suggestion.
The slider sets a personal strength (0 Clear to 100 Dark) that overrides it.
Left and Right move by one, Shift moves by ten, and Command-Delete resets to 65.
**Let extensions change it** returns to the selected package and keeps the
personal number for later. More Contrast and Reduce Transparency take
precedence. In settings.toml these are `native_glass` (default `false`),
`glass_strength` (0 to 100, default 65) and `glass_from_package` (default
`true`: a package's number is used in place of yours).

Run `keystack ext test plugins/estuary`. Preview without installing:
`keystack --demo --headless-render /tmp/estuary.png --demo-theme plugins/estuary/switchblade.toml --light`.
Put the folder with its `switchblade.toml` under `extensions/`, then summon
Keystack. Run **Use Estuary Colors** or step through **Settings → Appearance →
Color package**. The file equivalent is `color_package = "estuary"` in
settings.toml. A single palette applies in its matching appearance; choose
Always (`"ultraviolet:always"`) to use it in both. The package takes precedence
over your accent. A broken edit keeps the last valid palette until fixed or
removed. Missing or switched-off packages fall back without erasing your choice.
Use **Use Keystack Colors** (or `color_package = ""`) to reset.

### Immediate save (level 1)

Use `plugin.Save.now(secret, ops, expect_rev)` (opcode 25) only for a change
that must reach disk before you proceed. It uses the existing store or secrets
right. A successful call returns the new revision; a stale revision returns
`Conflict`, a failed write returns `Io`, and neither publishes the candidate.
Only the first immediate save in a turn may sync. Further valid calls return
`RateLimited` **after** applying the change in memory for deferred persistence;
do not blindly retry them. The same answer comes when another program holds the
store at that moment: the change is not on disk yet and is saved after the turn.
Ordinary commits remain deferred. While a save waits for such a lock, Keystack
holds back your messages and your new screen until it is on disk. After 250 ms the
person reads that it could not be saved yet, and the save is tried again. Your new
screen stays back until the change is on disk, or until it is refused for good: then it
comes with the failure. A change
made with `expect_rev` for a revision that another program replaced is dropped,
and the person is told. Adapters must
use one TurnOutcome per event and `spawn_with` / `send_event_with` with a
`Persistence.save(secret, previous, next)` implementation that compares and
replaces atomically. Legacy adapters refuse the immediate write. The launcher
must reconcile successful snapshots with its other instances.

### Offline test driver

`plugin.host.exercise_command(wasm, grants, ctx, turn, fixtures)` uses deterministic
entropy, an in-memory disk and the supplied clock/clipboard snapshot. It records
but never executes external effects. Feed fake completions, ticks and form events
as fixtures. The driver draws twice per turn, rejects divergent output or host
state, repeats each exposed action twice and cold-starts a separate instance
from each durable save prefix. The result counts turns, actions, effects and
restarts; it contains no guest data. This checks observable purity, not every
byte of guest allocator scratch space.

### Answers in search (`root.answer`) and cards (`root.widget`)

```toml
[[places]]                 # schema = 3
at = "root.answer"
command = "suggest"        # a command of the package, without a mode

[[places]]
at = "root.widget"
name = "top-story"
title = "Hacker News"
refresh_s = 300
```

Schema 2 writes these as `mode = "inline"` on the command and as `[[widgets]]`. Both forms mean the same.

- **Inline Root search:** A WASM command in `root.answer` is omitted as a static
  Root row (while staying toggleable in Settings › Extensions). On non-empty Root queries, Keystack
  debounces for 120 ms, lazily spawns the plugin with `Trigger.Inline { name }`, sends
  `Event.Query { text, composing: false }`, and merges `View.Inline` items (up to 5 per provider,
  10 total across up to 8 active providers). Non-`fallback_only` items insert ahead of fallback rows;
  `fallback_only = true` items append only when there are zero non-fallback regular rows. `Return`
  runs the first non-destructive action, `⌘K` lists all item actions, and `Tab` applies a non-empty
  `completion`. Inline instances close and zero their memory when the panel hides.
- **Root widget strip:** Each `root.widget` card of an enabled pack is refreshed while
  the panel is live and visible using `Trigger.Widget { name }` (at most once per `refresh_s`,
  minimum 60 s). The host caches the returned `View.Widget(WidgetCard)`, closes the instance as soon
  as no HTTP requests remain in flight, and appends cached cards to the empty Root widget strip up to
  the 3-card strip limit. Activating a card with a non-empty `command` launches
  `ext:<slug>/<command>` with `arg`.
- **Settings that cannot be read:** When the saved settings or passwords of an extension are there but
  cannot be read, its commands, inline search, widgets and background runs do not start. Keystack says
  so once and leaves the file as it is. They start again when the file can be read.

### Panel events (`app.shown` and `app.hidden`)

```toml
[[places]]                 # schema = 3; schema 2 writes [hooks] on_show = true
at = "app.shown"

[[places]]                 # [hooks] on_hide = true
at = "app.hidden"
```

They need no `background` right. A plugin can opt in to panel visibility events even when its own view is not open.
Neither runs unless it is named, and `keystack ext install` lists opted-in hooks in the permission
summary. Disabled packs are skipped (and pruned immediately when switched off while visible).
A hook never runs before the person approved this version of the extension (Extensions, Details, or
`keystack ext approve <slug>`).

- **`app.shown`:** Spawns the plugin with `Trigger.Lifecycle` and sends
  `Event.PanelShow { mode }` once when the panel opens, where `mode` is the active view name
  (such as `"root"` or `"clipboard"`). Navigating inside the panel does not start another pair.
  A plugin with `app.shown` alone closes immediately once it has no pending timers or yields.
- **`app.hidden`:** Sends `Event.PanelHide { mode }` once right before the panel hides
  (Escape, closing command, hotkey toggle, or focus loss). When `app.shown` is also named, the
  same instance stays alive while the panel is visible so in-memory state and timers carry across
  the pair; after `PanelHide`, the host flushes logs and closes and zeros the instance.
- **Budgets and isolation:** Each hook turn is capped at 500,000 fuel (vs. 5,000,000 for
  interactive commands), up to 8 hook plugins per transition, with a 10 ms total wall-clock budget
  across plugins. When no pack names them, show and hide take a zero-allocation fast path.
  Traps and fuel exhaustion are logged and never prevent the panel from opening or closing.
- **Privacy and sandbox:** Lifecycle hooks are not user gestures and never receive the search query,
  selected text, clipboard contents, or secrets. Even if declared in `[capabilities]`, `http`,
  `secrets`, `notify`, `clipboard`, `selection`, and `open` are withheld during hook turns (only
  `store`, `sensitive`, and the memory budget carry over), and `Shell.close()` is ignored. Secrets
  are never loaded or synced into hook instances, and outbound HTTP requests, secret reads/writes,
  and notifications are denied. Hooks stay strictly inside the WASM sandbox (no shell execution and
  no OS input-source APIs).

### Detail panes and metadata

`detail` on a list item, and the body of `plugin.detail`, are Markdown: headings, bold, italic, inline
and fenced code, lists, quotes, rules, `[label](url)` and bare links. Put facts in `metadata` instead of
a bullet list. Rows appear under the body in a split pane, or beside it in a full `Detail` view.

```blood
plugin.item(story.id, story.title,
    subtitle: "example.com",
    accessory: "744",
    accessory_icon: "bubble.left",
    metadata: [
        plugin.meta("Author", story.author, icon: "person.crop.circle.fill"),
        plugin.meta_link("Discussion", "", story.url),   // empty text shows the URL without its scheme
        plugin.meta_sep(),
        plugin.meta_tags("Topics", ["wasm", "macos"]),
    ])
```

- The pane already shows the item's title, so skip a leading `# title` (a repeated one is dropped).
- Links are clickable only for `http://` and `https://` URLs whose scheme `open` lists. Others read as text.
- The host keeps 32 rows and 12 tags per row, and shortens long titles, values and tags.
- Rebuild a plugin to use the new rows. Plugins built earlier keep working as they are.

### Images and copying image files

`plugin.item` (`ListItem`) and `plugin.grid_item` (`GridItem`) accept an optional `image:` URL
(CBOR key `im`). Keystack fetches and decodes images on the host for visible rows and tiles only,
falling back to `icon` while loading, on error, or in `--demo`.

To copy or paste an image file from a URL, call `plugin.Clipboard.copy_image(url)` or
`plugin.Clipboard.paste_image(url)` (or set `Clip.image_url`, CBOR key `im`). Both require
`clipboard = "write"` (or `"read_write"`) and a direct user gesture. GIFs are validated and copied
or pasted as `.gif` files so animation is preserved; PNG, JPEG, and WebP images are transcoded to
PNG off the UI thread (on Linux, the host transcoder currently accepts PNG and GIF).

- **URL policy:** Only public `https://` URLs (up to 2,048 bytes) whose host matches `[capabilities].http`
  are allowed. Plaintext `http://`, `file://`, `data:`, userinfo, IP literals, `localhost`, and
  local/intranet suffixes are rejected, and redirects are not followed.
- **Limits:** Up to 4 concurrent preview fetches, 4 MiB max per preview (scaled to 512 px), 8 MiB
  max per copied/pasted image (scaled to 2,048 px; GIF headers up to 4,096 px), and a per-plugin-keyed
  `0600` LRU disk cache capped at 64 MiB and 512 files.
- **Previews:** Plugin list rows and grid tiles currently show still previews; animated GIF playback
  inside plugin grids is not yet enabled.

## Sandbox & ABI (`plugin_abi = 1`)

- **Isolation:** bounded linear memory (16–64 MiB), separate per-event and per-view fuel budgets,
  call-depth and table caps, runtime-enforced `[capabilities]`, single SSRF-safe URL policy (no
  redirects followed automatically, no userinfo/CRLF/non-ASCII), sanitized UI strings (C0/C1, bidi
  overrides, and zero-width spoof characters stripped), and linear memory zeroed on trap or close.
- **Pure views:** `plugin_host_call` is rejected at runtime during `start`, `__wasm_call_ctors`, and
  `plugin_view`.
- **Zero-reentrancy Wasm ABI** (CBOR payloads in `libs/plugin/`, hosted by `libs/plugin-host/`):
  - Imports (`env`): `plugin_input_read(ptr, len) -> i32`, `plugin_output_write(ptr, len)`,
    `plugin_host_call(op, ptr, len) -> i32`, `plugin_host_reply(ptr, len) -> i32`.
  - Exports: `memory`, `plugin_abi_version() -> i32`, `plugin_init(input_len) -> i64`,
    `plugin_update(handle, input_len) -> i32`, `plugin_view(handle, slot_id) -> i32`.
- **Tier 1 views:** `List` (with optional split detail pane and host-side or plugin-side filtering),
  `Grid`, `Detail` (with metadata, vertical scrolling, and `pin_bottom`), and `Form` (`Text`,
  masked `Secret`, `TextArea`, `Checkbox`, `Dropdown`, with vertical scrolling that keeps the
  focused field in view). Actions with `confirm` text or `destructive = true` display an inline
  confirmation prompt (`↵` to confirm, `⎋` to cancel) before firing.

## Current limits

- Custom `Decl` UI views, host-brokered OAuth, alarms, and `ClipWrite`
  auto-clear TTL are planned follow-ups.
- Plugin secrets are stored in atomic `0600` files inside Keystack's data directory
  (not yet the OS keychain).
- `libs/bwasm` executes on the launcher's main loop bounded by fuel; moving execution to a dedicated
  background worker thread and fuzzing `libs/bwasm` are planned before loading untrusted third-party
  plugins.
