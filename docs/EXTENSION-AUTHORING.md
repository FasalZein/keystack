# Authoring an extension

Manifest and TypeScript projects need only the installed app. Use Create Extension,
choose what it should do (a recipe for rows from a site stands first), and press Cmd Return (Ctrl Return on Windows
and Linux). Open a file with Return, edit it and press Cmd R to test again.

For Blood projects only, set the location of your trusted checkout:

    export KEYSTACK_SDK=/absolute/path/to/the/checkout

The checkout supplies the pinned Blood compiler and build script. For isolation, set `SWITCHBLADE_HOME` to a new directory
before starting both Keystack and the CLI. Do not point it at your project.

## Pick a template

    keystack ext create crates         # a recipe, the default: rows from a site without code
    keystack ext test ./crates

A [recipe](RECIPES.md) is a few lines of text in `recipe.txt`. Start here, and take TypeScript or Blood when it is not enough.

    keystack ext create docs --template manifest
    keystack ext test ./docs
    keystack ext dev ./docs

The [manifest](EXTENSIONS.md) starter is a URL command. Edit `switchblade.toml`
and its expected expansion in `fixtures.json` together. No compiler is needed.

    keystack ext create hello --template blood    # --template wasm also works
    keystack ext test ./hello --json
    keystack ext dev ./hello

The [WASM](PLUGINS.md) starter is a list with two copy actions. Edit
`plugin.blood`. `ext new` is the older name of `ext create`.
For a distributable release, run `bash scripts/build-plugin.sh ./hello` and
ship `switchblade.toml` and `plugin.wasm`. Use Git Bash on Windows. The script
checks for LLD 22+ for the pinned compiler, including Homebrew versioned
formulae, Linux LLVM directories and Windows LLVM. Set `BLOOD_WASM_LD` to an
explicit compatible wasm-ld executable to override lookup.

    keystack ext create palette --template typescript
    keystack ext test ./palette

    keystack ext install ./palette
    keystack ext approve palette
    keystack ext dev ./palette

    keystack ext create dusk --template look

A look is colours, interface words and keys in one file, without code or rights.

The [script starter](../src/exthost/README.md) includes `switchblade.toml`,
`main.ts`, `keystack.d.ts` and `tsconfig.json`. The app tests the view offline. Set
`KEYSTACK_SDK` and put `tsc` on PATH for additional strict static checks. Use `script = "main.js"` for JavaScript.
A script has one foreground command, written in `schema = 3` (more beside a footer or a group: [EXTENSIONS.md](EXTENSIONS.md)). Every new generation requires an approval, even
without extra permissions; the answer that installs it from Find gives it. The test runs the script once with synthetic input, no
rights and empty stores. It checks syntax and the returned view, not TypeScript types.

## Find and review extensions

Open Test Extension and press Cmd D (Ctrl D on Windows or Linux), or use
Find Extensions in launcher Settings. Search the bundled sample catalog without
sending a query anywhere. Paste an absolute project folder or a GitHub release
spec such as `github:owner/repository@tag`. Return requests a review, including
an explicit download for GitHub. Use the arrows to read the current and proposed
rights. Only Cmd Return (Ctrl Return on Windows or Linux) confirms. Escape backs
out. Restore returns to the previous installed generation, not your source files.
Switch off a pack in Extensions to keep it installed but hide its commands.
Remove keeps data. Purge also removes stored data, secrets, logs and personal icons.
After removal, use Purge on the retained data row or retry with
`keystack ext remove <slug> --purge`. A damaged icon index does not prevent
the app from deleting the data, secrets and logs.

    keystack ext discover field
    keystack ext install catalog:copy-field
    keystack ext rollback copy-field        # inspect before adding --yes
    keystack ext icons
    keystack ext icon copy-field book purple
    keystack ext icon copy-field/copy png /absolute/path/picture.png
    keystack ext icon copy-field/copy reset

The bundled examples are protected by a SHA-256 pin in the app, not by a
test signing key. The app does not fetch a public catalog. Remote verification
is disabled until a publisher key, signed expiry, clock and persistent highest
accepted sequence are configured. Direct GitHub and folder installs are
unverified. Check the SHA-256 digests against a trusted source before confirming.
GitHub downloads use system curl. On Windows the app runs curl.exe from
System32 with SystemRoot, not from the current folder. Optional SDK checks
use Git Bash and Node from Program Files and the global npm TypeScript
installation under APPDATA. Neither tool is needed for the default starter.

Use a static 8-bit RGB or RGBA PNG, not interlaced, at most
512 by 512 pixels and 256 KiB. Command choices override pack choices. Reset
falls back to the pack or shipped artwork. Reopen the launcher to reload.

## Offline checks

`ext test` reads the strict manifest and builds into a temporary directory
when `package.blood` is present. With only a prebuilt module it validates that
file. Blood sources without `package.blood` fail rather than testing stale output.
The CLI checks every command even without a fixture. Failures exit 1;
`--json` prints one object on stdout. A successful command row gives its name,
turns, actions, effects and restarts. A failing row includes an error instead.
Manifest-only commands use zero turns: the CLI checks expansion without
opening links, running scripts, sending prompts or launching programs.

Optional `fixtures.json` is a JSON object keyed by command name. Use synthetic
inputs, never real secrets. Invalid JSON, unknown commands and invalid events
fail the check. Example for a WASM command named `open`:

~~~json
{
  "open": {
    "arg": "demo",
    "events": [
      {"type":"query", "text":"demo"},
      {"type":"select", "id":"first"},
      {"type":"action", "id":"copy", "item":"first"}
    ]
  }
}
~~~

For typed arguments use `arguments` (an object of string values, in declaration
order) instead of `arg`. Supply up to 128 events per command. Other events:
`back`, `refresh`, `submit` with a `fields` object of text values, `tick` or `paste`
with a positive numeric `id`, and `http` with numeric `id`, HTTP `status` and string
`body`. `answer` with a numeric `id` stands for the answer to a folder or app request: `text` of a file,
`files` (an object of names to a size or `folder`, both as text), `said` for what an app returned, or none of
these after a file was written. Use IDs matching the guest's pending requests. The [offline driver](PLUGINS.md#offline-test-driver)
uses deterministic entropy and simulated storage, compares repeated draws,
replays exposed actions twice and probes cold restarts after saves. Effects
are counted, not executed. For a manifest command, provide `arg` and optionally
`expect` (the expanded URL, AppleScript, JSON-encoded argv string, or raw prompt).

## Develop, install, update and remove

`ext dev` is for trusted, local projects. It installs on first success, polls
for changes and publishes each successful, stable build without prompting.
The new private manifest points at a separate generation. A failed edit keeps
the previous copy live. Keep the original slug, and use Ctrl-C to stop. The CLI
sends `ext_reload` to the app's control socket (override with
`SWITCHBLADE_CONTROL_SOCK`). If the app is closed or too old for this request,
start or restart it; the tested files are already installed.

    keystack ext install ./hello       # reads the release files, not the source build
    keystack ext install github:owner/repository
    keystack ext update hello
    keystack ext update               # review the whole batch before accepting
    keystack ext remove hello         # --purge also deletes stored data

Install records the resolved local source or GitHub release spec privately in
the generation directory. A pinned tag stays pinned. Projects installed by
`ext dev` rebuild and test from their development folder on update. The CLI uses
the checkout recorded by `ext dev`, not scripts in the current directory. To
switch checkouts, set `KEYSTACK_SDK` to an absolute path. Reinstall
older packages once to record a source; bulk updates skip untracked packages.
Update checks identity and module validity, shows current and proposed rights,
and requires `--yes` for non-interactive use. Only approve trusted sources.

A running Keystack loads each version that `ext dev` publishes. For WASM, if the new
module fails to start or draw, the running version stays. Script edits that fail
the offline check are not published. Review and approve a successful edit before
it can run; the CLI asks the app to reload again on approval.

Extra rights (programs, files, snippets, background runs, AI, starting commands)
work only after you allowed them for exactly this manifest and code:

    keystack ext approvals            # what each extension asks for
    keystack ext approve hello        # shows the rights and asks
    keystack ext revoke hello

`revoke` tells a running Keystack at once: a running copy of the extension and a
start that waits end then. A changed file or a wider right asks again. Without a terminal, pass
`--digest <review digest>` as printed by `approvals` (`review_digest` in JSON).
This covers the manifest, code and pinned program digests.

All candidates are staged before publishing. A private rollback journal protects
multi-package updates; if a replacement fails, earlier publications are restored.
A process interrupted mid-commit recovers at the next mutating extension CLI
command. A concurrent reader may see individual replacements during that window;
there is no global atomic directory swap. Recovery refuses to overwrite an
unrelated external edit. Old module generations remain available to active readers
until removal.
