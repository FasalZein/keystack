# Measuring panel frames on macOS

This diagnostic records the launcher's **base Metal drawable** in a visible window. It cannot
measure a display in headless mode. It never records key values, text, images, titles, paths or
result identifiers. The file contains sensitive interaction timing; keep it private.

## Record

Use a separate checkout or worktree. Building replaces the app in that checkout's `.build`.
Ordinary builds contain no recorder. Build once with the diagnostic enabled:

```sh
KEYSTACK_FRAME_RECORDER=1 ./scripts/build.sh --release
```

Omit `--release` to reproduce a local development build. The instrumented app only opens a file
if given a new path via `KEYSTACK_FRAME_LOG`. Run it yourself when it is safe to use the window;
ensure the intended copy is the one running. For synthetic content:

```sh
capture=$(mktemp -d)
KEYSTACK_FRAME_LOG="$capture/frames.csv" ./.build/switchblade --demo
# Use the panel for ~30 s, then quit normally and wait for exit.
./.toolchain/0.0.30/blood run tools/frame_summary.blood -- "$capture/frames.csv"
```

Include short and long queries, held arrows, scroll, and opening/closing Actions. Pause between
activities. Demo does not register global hotkeys. For actual hotkey-to-present timing the owner
must deliberately run a live session instead. Do not run two copies competing for the hotkey.
The launcher's first paint has no preceding key. Reopening from Finder can supply a host-stamped
summon, not a hardware key timestamp. An existing output path is refused, never overwritten.
The file is created private (0600) and close-on-exec; use a fresh directory for each run.

## Interpret

* All timestamps and durations are in **µs**. `input_us` is the oldest matching NSEvent or Carbon
  timestamp in the delivered poll batch. `host_stamp=1` marks the fallback to the host event clock
  (e.g. a programmatic summon or IME commit); it cannot include earlier OS queueing. Multiple inputs
  in one batch produce one latency, classified by that oldest input. This measures the next submitted
  update, not a guarantee every input changed pixels. Unpainted batches expire at the next poll.
* `poll_us`: native poll returning. `update_us`: encoded frame arriving at the native host.
  `drawable_wait_us`: base nextDrawable only. `present_us`: immediately before registering the
  presented handler and calling present or presentDrawable. `screen_us`: the drawable's presentedTime,
  **not** handler time, command-buffer completion or proof of an unobscured display. A pre-show
  drawable can precede the window becoming visible. Independent Core Animation (e.g. summon lift)
  and sibling overlay surfaces are not measured. `sync` marks transaction-synchronized presents.
* p50/p95/p99 are nearest-rank input-to-screen latency over displayed input frames. `late` counts
  those exceeding one budget; input phase alone can do that. `queue95`, `update95` = input→poll and
  poll→update; `metal95`, `drawable95`, `screen95` = update→present, its drawable-wait component,
  and present→screen. They are separate percentiles, not additive. A dash means no observations.
* `hz` is the running display link's requested interval inverted and rounded, otherwise the screen's
  nominal maximum (0 if unknown). It is not an independent measure of panel scanout. `missed`
  estimates missing refresh slots only when the prior shown frame requested another frame
  (`active=1`): nearest whole periods minus one. Variable refresh or rate changes can affect it.
  `active_gap_max` is the longest such gap. `gap_max` includes idle time but not across hide/show.
  Gaps are charged to the arriving frame even when its kind differs from the previous frame.
* `unshown` counts callbacks with zero presentedTime. Missing submissions are sequence holes (e.g.
  nil drawable or no callback); a missing final callback cannot be detected. `coalesced` counts
  extra inputs sharing a displayed frame. `other` includes animation, pointer and non-input redraws.
  Only the summary sorts out-of-order callbacks. Stop recording before summarizing.

Run `./scripts/test-frame-recorder.sh` for a deterministic fake drawable and analytical latency
and gap checks. It requires the pinned toolchain and macOS SDK, not a window or OS input.
