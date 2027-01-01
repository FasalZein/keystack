# One-shot JavaScript / TypeScript worker

Keystack builds `keystack-js` beside the launcher. The helper links the vendored
[PsychoScript core](../../libs/psychoscript/VENDORED.md), not its OS host or Node.
Only the launcher chooses the helper path, relative to its loaded executable.

## Installation and review

From the installed app, without Node, Bash or a source checkout:

    keystack ext create demo-notes --template typescript
    keystack ext test demo-notes
    keystack ext install demo-notes
    keystack ext approvals
    keystack ext approve demo-notes

Find **Demo Notes** in search. A script is one foreground view command in a
schema 2, abi 1, features 1 manifest. Use `script = "main.ts"` or `script = "main.js"`
instead of wasm. Only safe relative paths are accepted. The launcher requires
approval even for a script with no requested capabilities. Noninteractive script
approval takes `--digest` with the **review_digest** from `ext approvals --json`,
not just the source hash. The review binds manifest, code and program digests.

`ext dev demo-notes` watches the source and requests reload after publishing.
The offline test launches the script with a demo query, no rights and empty
stores. It checks syntax and the returned view, not types. Set KEYSTACK_SDK
to a checkout with tsc on PATH for additional strict type checking. A failed check preserves the previous
generation. Approve a changed generation again before running it.
`ext update demo-notes` reads the recorded source. Use `ext revoke demo-notes`
to withdraw permission and `ext remove demo-notes` to uninstall.

## Authoring

[search.ts](search.ts) shows a searchable split list and detail action. It needs
no grants. [form.ts](form.ts) saves a demo note, shows a toast and re-reads the
note in the same invocation. It needs `store` and `notify`. Copy the adjacent
[declarations](keystack.d.ts) to use completions. Each file is its own program:

    tsc --strict --noEmit --target es2020 src/exthost/search.ts
    tsc --strict --noEmit --target es2020 src/exthost/form.ts

Write `function main(): View` (omit the type in JS). The worker appends a fixed
call to main, so author lines and UTF-16 columns don't shift. Erasable TS only;
no module loader, package resolution, filesystem, process or direct network API.
The event supplies `query`, `action`, `itemId`, `submitted`, and `fields`. In a package with
places `action` holds the command's name until the person chooses an action. Return
list, grid, detail or form objects with actions. An action's id and the selected
item id arrive on the next invocation. State belongs in the scoped store.

`host("http", url)` waits for a UTF-8 GET body in the isolated child.
`host("http", { url, method, headers, query, body })` sends GET, HEAD, POST, PUT,
PATCH or DELETE with up to 16 headers (names go lower case), 32 query values and a
32 KiB text body, and gives `{ status, headers, body }`. An answer holds up to 1 MiB
(64 KiB while the extension has a password with sites in use: that answer is searched
for the password on the launcher's main loop; a Raycast session stays at 64 KiB).

Passwords: name a password field with sites in the manifest and put
`{secret:NAME}` in a header, query value or JSON/form body, for example
`headers: { authorization: "Bearer {secret:token}" }`. The launcher fills it in only
for that password's sites and takes it out of the answer; the script never reads it.
A form field `{ kind: "secret", sites: ["api.example.org"] }` gives the script a
stand-in such as `{secret:answer:1f3a…:pin}` instead of the typed text; it is filled
in like a saved password, only for those sites, only by the open extension, and is
gone when the screen closes. Each site must be in the approved http sites, else the
form is refused. Without `sites` the field arrives as text, as before. A typed
password goes into a header or a JSON/form body, never into the address: a query
value with its stand-in is refused ("a typed password cannot go into the address").
Once given, the typed password is searched for and hidden in every later answer to
the extension, in every turn and every later screen, until Keystack quits (memory
only). A form drawn again with other or no `sites` for that field clears what was
typed in it. Under each password field the launcher writes who can read it ("Sent
only to …; the extension cannot read it", or "The extension can read this
password"); the field's `error` gets its own line under the label and never takes
the note's place. That note is the only notice: the approval page says nothing about
typed passwords, as the sites are known only when the form is drawn.
Authorization and Cookie are refused without such a placeholder. `secretGet` and
`secretSet` still work for old scripts but hand the password to the script: use
placeholders instead.

More calls can
follow; the launcher never waits on that pipe. The numeric spelling, e.g.
`host(20, "note")`, and the names share one operation table in calls.blood.in.
Run types.sh to regenerate declarations from the adjacent @ts annotations.
Op 90 ("extension") accepts a typed request. For example, with the notifications
capability, call `host(90, { kind: "notification", message: "Done" })`.
The supported request kinds are listed in keystack.d.ts. They go through the
launcher's normal grant and gesture checks; no raw CBOR is accepted from JS.
Programs, AI, command starts and snippet adds require a user action and keyboard
confirmation (Command–Return or Ctrl–Enter).

Native programs run outside the sandbox, with guest-selected arguments. Only
approve a program when you trust everything it can do with those arguments.
Every invocation rechecks the exact absolute path and approved SHA-256. The
reader rejects links, writable-by-others parents or files, non-native files and
known shell/interpreter names. File size is limited to 128 MiB. This does not
determine the behavior of arbitrary binaries (for example a renamed interpreter)
or protect against a same-account process racing the native launch.

## Launcher entry

See [process_tests.blood.in](process_tests.blood.in) for a complete scoped fork
and frame pump, including synthetic HTTP completion. Use one JsBroker per guest,
created with requested and approved grants and that guest's PluginKv stores.
Run one JsRun per event; never accept the event origin, executable, approval or
store identity from guest code. Supply only a validated basename and the typed
query/action/submit event, not an unrestricted InitContext or a secret snapshot.

1. JsRun.new(JsScript { binary, file, source, query }, event) creates a fresh mailbox.
   Call js_execute(run) inside a scoped fork with SystemProcess, as in the test.
2. Until js_finished(run), pump the UI and call js_poll_connected(run, mut
   broker, turn, mut outcome). Consume effects exactly once via the WASM handlers. Return each
   network response with js_http_done(run, mut broker, request_id, result).
   The launcher provides LauncherBroker; the tests provide plugin.host.Broker.Offline.
3. On a new key, hide or shutdown, call js_abort(run, mut broker, mut outcome).
   This revokes the old mailbox, drops any unpublished view and cancels pending
   HTTP. The worker aborts/reaps the ChildPipe on every path. Join the task and
   call js_finish(move run, mut broker, mut outcome) even after cancellation;
   flush dirty stores and any last cancellation. Render only current successes.
   Already dispatched user effects are not rolled back.

## Private wire and limits

The child enters its OS policy before the ready byte `+`. Parent writes `#`,
a little-endian u32 length and CBOR [file, query, source, encoded event]. Each
child message is a u8 operation, u32 LE length and plugin ABI CBOR. Nonzero op
requests one HostReply (u32 length + CBOR); zero ends the stream with a View.
Exactly one call may be outstanding. A result requires clean exit, exact length,
independent decoding, sanitization and identity checks. Failed worker diagnostics
are bounded, sanitized text. Unlocated VM limits point to the start of the file
and are explicitly marked, not presented as a precise fault location.

- 64 KiB source, 128 KiB request, 64 KiB frames, 32 calls, 128 rows/fields,
  100k VM steps, 4 MiB VM heap, 8 s wall deadline including broker waits. Only a wait for a device (TALK) is
  not counted, up to 60 s in one run; the launcher keeps that clock, the worker's own ends at 68 s.
- macOS: custom deny-default sandbox profile. The sandbox_init API is deprecated;
  fail closed if unavailable. Linux: close inherited descriptors, no_new_privs,
  architecture-specific seccomp allowlist, 512 MiB address space. Unsupported
  syscall emulators fail closed. Both set CPU and core limits, not an RSS limit.
- Windows 11: trusted relay re-launches only itself under a zero-capability LPAC,
  restricted child policy and a single-process, 128 MiB kill-on-close job. Only
  stdio pipes cross. AppContainer is ACL-based, not a promise that even Windows
  system resources are inaccessible. Windows execution belongs to windows.yml.

## Verification

    src/exthost/build.sh test core   # native probes, trial and real broker, VM tests
    src/exthost/launcher.sh         # POSIX: real frame pump, crash, timeout and next query
    src/exthost/lint.sh              # style for staged .blood.in files
    src/exthost/build.sh             # rebuild without the test probes
    src/exthost/bench.sh             # 50 checked trial queries; uses oracle from test

Don't build concurrently in the same .build/exthost workspace. Windows uses
build.sh test for the native probes and broker flows. The POSIX supervisor and
colors.ts retain the original EOF-framed demo/benchmark protocol for comparison;
the launcher does not link or invoke that supervisor. Windows and POSIX probes
run in the actual test worker before it consumes any script.
