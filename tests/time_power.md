# Stopwatch, Keep Awake and Wi-Fi (offscreen only)

Run from the repository root after a local unsigned build. This flow uses only demo services, a temporary profile and a private socket. Do not run against a live launcher.

```sh
bin="$PWD/.build/switchblade"
export HOME="$(mktemp -d)" SWITCHBLADE_HOME="$(mktemp -d)"
sock="/tmp/ks-time-$$.sock"
"$bin" --demo --headless-daemon --socket "$sock" & pid=$!
ctl() { "$bin" ctl --socket "$sock" "$@"; }
# Wait for the ready banner.
for query in 'stopwatch' 'keep awake for 45 min' 'keep awake until 6pm' 'keep awake for 1 hour' 'turn off wifi' 'turn wifi off' 'turn on wifi'; do
  ctl search "$query"
done
ctl run stopwatch --reveal
ctl screenshot "$HOME/running.png"
ctl run 'keep awake for 45 min'
ctl search 'Stop Keeping Awake'
ctl search 'keep awake'
ctl screenshot "$HOME/awake.png"
ctl run 'Stop Keeping Awake'
ctl run 'turn wifi off' --reveal
ctl screenshot "$HOME/review.png"
ctl quit
wait "$pid"
```

Expect Stopwatch first in empty Root while counting; the Keep Awake subtitle names the end time while active. The Wi-Fi command asks for confirmation, never disconnects. On hosts without direct power control expect Open Wi-Fi Settings instead. For the complete keyboard sequence (including lap, pause, copy, resume, reset and confirmation after drawing) run `./scripts/test.sh src/timers/time_power_tests.blood`. The test injects clock and input events through the in-memory launcher, not OS keystrokes.
