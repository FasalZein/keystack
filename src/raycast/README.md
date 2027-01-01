# Raycast import (preview, macOS only)

The separate helper contains React 18 and an independent adapter. It runs
one approved TSX command in system JavaScriptCore, not a browser or a Node
shell. It never scans a Raycast installation. The launcher draws native
plugin views. Installing a command does not start its code. Disable the
extension, revoke its approval, or turn off the existing plugin.screen part.
The normal launcher build does not install the helper or depend on npm.

## Build and import

From the repository root with the macOS SDK, Node 24 and npm already on PATH:

    cd src/raycast
    npm ci --ignore-scripts --no-audit --no-fund
    npm run check
    ./build.sh
    npm test
    node --test --test-concurrency=1 import.test.mjs
    node import.ts 8f7ec57a2d499b462710acc00f82e5ef7e5803dd http-mime index ./mime-demo store copy

Choose a new destination. The import command takes a full commit ID,
a directory name from github.com/raycast/extensions, a command name, a new
output directory and optional grants. No extension code runs during import.
The script fetches only the public repository, verifies its Git blob IDs,
checks the manifest license and preserves notices. It handles MIT folders
with an npm v2 or v3 lock and one src/<command>.tsx, .ts, .jsx or .js entry.
Package identity and all generated code still need review. No discovery
through Raycast servers. No login. The importer uses the GitHub API as a
public client; rate limits and missing files fail the import.

The add-on's locked npm project installs esbuild 0.28.2 and platform packages
with scripts disabled. esbuild runs outside the launcher. The runtime aliases
React and the Raycast interfaces instead of installing the SDK. Other JS
dependencies require registry tarballs with SHA-512 integrity in the source
lock. The importer writes a minimal project into an isolated new directory,
uses a cold npm cache and disables scripts, package bins and audit requests.
Unresolved, native, peer or optional dependencies are not supported. Review
the additional licenses in the import record before distributing anything.
The worker itself never invokes a package manager. No application code is
fetched implicitly at startup. This is a developer add-on, not a signed
release package. Never patch a signed app.

The importer writes switchblade.toml, main.raycast and source.json. The latter
records the public commit, input hashes, selected grants and final SHA-256.
A revision header is a claim, not proof of origin. The approval review labels
it as unchecked. A changed permission description requires fresh approval. The launcher checks the actual code and
manifest hashes on approval and again at execution. Use the existing CLI:

    keystack ext install ./mime-demo
    keystack ext approvals --json
    keystack ext approve http-mime
    keystack ext revoke http-mime
    keystack ext remove http-mime

Review before approving. Reimport a newer commit explicitly; update shows
current and proposed grants. No automatic new-code execution. Removal of a
valid installation revokes approval and deletes its private storage. Do not
point tests at an existing profile.

## Permissions and lifetime

The optional macOS executable must be next to the launcher. It initializes
an empty engine and system Unicode resources, enters a deny-default sandbox
and only then reads the command. Missing worker or sandbox means no launch.
No file, program, secret or custom-scheme right is offered. Other grants:

- store: brokered private key-value data, not a filesystem path in JavaScript.
  Operations are visible immediately in memory. A painted input turn saves
  its final revision on a scoped task while the launcher processes events.
  Timer-only turns accumulate until another input paints or the session closes.
  A crash can lose unflushed edits. An approval or revision conflict fails closed.
- notify: transient HUD and toast messages.
- copy or clipboard: text write or read/write, gated by user gestures.
- open: HTTPS links on a user gesture.
- https:HOST: brokered GET, HEAD, POST, PUT, PATCH and DELETE to an approved
  host, without redirects. At most 16 headers and a 32 KiB text or byte body.
  No GET or HEAD body, credentials, cookies, proxy or framing headers.

One scoped child stays alive across input. The initial CBOR frame includes the
source. Further frames contain only the query and typed event. Each complete
view is decoded independently in the launcher. Op 254 requests another tick,
not a privileged action. Mount effects, promises, timers, React state and the
navigation stack survive. The launcher pumps frames while the VM is busy.
Escape stops a running command; closing its view tears it down. Limits:
2 CPU seconds and 8 seconds wall per turn, 30 CPU seconds and 15 minutes
per process, 2 minutes idle, 10,000 turns, 32 host calls per turn, 64 KiB
code and response frames, 128 KiB requests, 128 visible items, 12 pages,
256 timers and a sampled 128 MiB process footprint. The footprint watcher is
not a hard RSS guarantee. Linux and Windows fail closed pending native ports.

## Compatibility and proof

List sections, search, accessories, split detail, markdown Detail, Grid,
Form, action menus, push and pop, basic preferences, LocalStorage, Cache,
fetch, open, clipboard, toast/HUD and typed no-view commands have adapters.
Confirmation uses a Detail with Cancel first; Back dismisses. useForm,
usePromise, useCachedPromise and useLocalStorage cover common operations.
The optional binary includes browser modules for POSIX paths, buffers,
query strings, events, string decoding and SHA-2. Keep the generated
keystack-raycast-NOTICES.txt beside it. Random bytes come from the OS.
The URL, util, assert, timers and os adapters are subsets, not a Node loader.
There is no process environment, shell or private home path.
This is not every API overload. Native icons and custom controls are not
fully mapped. Live changes are coalesced; password values are sent on submit only.
Environment fields are partial. No streaming HTTP,
OAuth, native programs, account services or unrestricted Node modules.
Timers are cooperative, not real-time. One command per installed slug.

For the opt-in proofs from the repository root, use temporary HOME and
SWITCHBLADE_HOME, KS_RAYCAST_TEST_DIR and KS_RAYCAST_FLOW_DIR set to the
absolute .build directory, and SB_PLUGIN_PROOF_DIR set to a new output
directory. Build the worker first, then run:

    src/raycast/samples.sh
    src/raycast/workflows.sh "$PWD/.build/raycast/flows"
    ./scripts/test.sh src/raycast/raycast_tests.blood src/raycast/workflows_tests.blood src/raycast/raycast_install_tests.blood

The workflow script fetches a public JSON response. The headless test checks
the extension's own GET via the simulated HTTP transport and replays that
response. The test uses a simulated clipboard and real private temporary
files. No user account or real window is involved.

### Count first views, not imported names

After building, from src/raycast, set TMPDIR to a private scratch directory:

    node census.mjs /absolute/survey-all.json "$TMPDIR/blobs" "$TMPDIR/result.json" css-calculations

Use a new result path and omit the trailing folder names to run all 224.
The input is a JSON object with rows containing a name each. The script checks
membership against every ninth folder among the first 2,016 in the pinned
GitHub tree. This is an alphabetical sample, not a popularity ranking.
Keep the result only and discard the private cache. No account is needed.

The importer checks source blobs against Git object IDs. Each successful
bundle starts in a fresh sandboxed worker with a synthetic launch, empty
preferences, empty arguments and simulated storage and clipboard. HTTP
receives an empty JSON array. No network or program call from a guest is
executed. A view is the first non-loading list, grid, detail or form frame,
including empty states, not the adapter's error detail or a no-view result.
The check allows up to three immediate continuation turns. It does not
qualify a command's subsequent actions, render a native screenshot for each
one, or prove that a real site's response or account would work.
