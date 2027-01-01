# Keystack on macOS

Keystack is a launcher made from Anomaly's [Switchblade](https://github.com/anomalyco/switchblade). On macOS it also has a separate, resizable window for settings, snippets and extensions.

## Build and open

On an Apple silicon Mac with Xcode:

	./scripts/install-toolchain.sh macos-arm64
	./scripts/build.sh --release --unsigned

Open **.build/Keystack.app**. This local build isn't notarized and doesn't update itself. After a new unsigned build, macOS may ask for its permissions again. Quit other launchers before you give Keystack their shortcut, and use only one text expander at a time.

Keystack can be installed beside Switchblade. It has its own bundle ID, local.switchblade.studio, and its own profile folder. Earlier versions were called Switchblade Studio: the bundle ID, the switchblade-studio:// links and the profile folder keep that name so that permissions, links and data carry over.

## Use

- **F9** opens the Keystack menu, as does the round button at the bottom left. Type to filter. Escape clears the filter, then closes the menu. Command-comma (Ctrl-comma on Windows and Linux) opens Settings. Choose Quit Keystack and confirm with Command-Return or Ctrl-Enter.

- **Move the launcher** by dragging an empty part of the search or bottom bar, a gap beside results or a group heading. Keystack remembers the position on each display. To put it back, drop it within 12 points of its original position or search for **Reset Launcher Position** and press Return.
- Search for **Keystack**, **Snippet Library**, **Ports**, **Activity Inspector** or **Extension Library**. The Keystack submenu is also in the menu bar. Use Command-F in the full window to filter the sidebar. In the compact launcher, cb and am are initial aliases for Clipboard and Activity Monitor. Change aliases from Command-K.
- **Snippets** manages text, keywords and private tags. Save edits before switching to another writer. JSON export is plain text. Run a snippet in the launcher for dynamic values and prompts. Expansion is off for new Keystack profiles. Enable it in Text Expansion only after turning off competing expanders. It needs macOS Accessibility. Per-app exclusions never override the built-in protection for sensitive inputs. Typed arguments still require the launcher. This is not rich-text or cloud/team snippet sync.
- **Ports** lists listeners in a separate launcher screen. Search by exact port number, process, owner or friendly name. In the main search, `:3000`, `port 3000`, `ports 3000`, `what is on port 3000`, `kill 3000` and `kill port 3000` all offer **Show port 3000**. Return opens Ports filtered to 3000. These searches do not read listeners until you open the screen.
- Use Command-Backspace (Ctrl-Backspace on Windows and Linux) to review a stop. Return cancels the review; Command-Return or Ctrl-Enter confirms. The app compares the reviewed identity, ownership, executable, listeners and connection count with a fresh reading before requesting SIGTERM. There is no automatic cleanup, privilege escalation or force-kill in this workflow. An application may ignore SIGTERM. The macOS signal API cannot make the last identity check and signal atomic.
- **Activity Inspector** covers processes, including processes without a listening port. CPU needs two samples. Missing data is not zero. No current connections does not establish that a service is unused.
- **Search Files** shows the last index and refreshes in the background on entry. Normal launcher searches can be stale until then. **Reindex Apps & Files** is still available. On macOS there is no continuous file-index watcher. App directories use nonrecursive vnode notifications. Use **Reload Applications** if a nested app change was missed. Screenshot search is separate and can use Spotlight. Keystack cannot disable macOS file recording or control the resource usage of other apps.

## Profile and extensions

Keystack uses ~/.switchblade-studio/config for settings, snippets.tsv, quicklinks.tsv, scripts/ and extensions/. The share/ and cache/ folders are siblings of config/. SWITCHBLADE_HOME replaces the whole profile folder. Typing rules use the bundle's own preferences. Do not publish your profile. To bring in Raycast's Snippets and Quicklinks, or a Raycast backup, use [Import from Raycast or Alfred](MIGRATING-FROM-RAYCAST.md).

**Extension Library** lists the extension files it finds. **Manage in Launcher** shows which are on. An extension can be a [recipe](RECIPES.md), a [manifest](EXTENSIONS.md), TypeScript or a [WebAssembly plugin](PLUGINS.md); [Writing extensions](EXTENSION-AUTHORING.md) compares them. Script Commands and commands with `argv` run local programs, so install only those you trust. A file in the list is not checked or approved by being there.

Extensions from the Raycast Store do not run as they are. A separate [preview](../src/raycast/README.md) can import single commands.

## Check a build

- ./scripts/test.sh runs the Blood tests. ./scripts/test-studio.sh runs the Mac tests of the window, and saves pictures when given a folder. ./scripts/test-watch-mac.sh checks how apps are found and watched.
- .build/switchblade --demo --motion-trace checks motion. .build/switchblade --bench-json and --bench-screens-json measure made-up workloads, not the time from hotkey to display.
- nm -u .build/switchblade should show no FSEventStream symbols. That only proves that the app itself doesn't import them.
