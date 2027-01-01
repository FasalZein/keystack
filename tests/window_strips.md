# Window commands — offscreen demo only

Run from the repository after an unsigned build. Set OUT to an empty artifact directory.

```sh
set -eu
bin="$PWD/.build/switchblade"
export HOME="$(mktemp -d "$PI_SCRATCH/w1.XXXXXX")"; export SWITCHBLADE_HOME="$HOME"
sock="/tmp/w1-$$.sock"
"$bin" --demo --headless-daemon --socket "$sock" >"$HOME/daemon.log" 2>&1 & pid=$!
ctl() { "$bin" ctl --socket "$sock" "$@"; }
trap 'ctl quit >/dev/null || kill "$pid"; wait "$pid"' EXIT
deadline=$((SECONDS+20))
until [ -S "$sock" ]; do kill -0 "$pid" && [ "$SECONDS" -lt "$deadline" ] || exit 1; done
for q in 'center half' 'first fourth' 'second fourth' 'third fourth' 'last fourth' 'minimize'; do
    ctl search "$q" > "$OUT/$q.json"
    "$bin" --demo --headless-query "$q" --headless-render "$OUT/$q.png"
done
for q in 'Center Half' 'First Fourth' 'Minimize Window' 'Restore' 'Restore'; do ctl run "$q"; done
```

Check the first result for each query: Center Half, First Fourth, Second Fourth, Third Fourth, Last Fourth, Minimize Window. Only the explicit runs activate commands. Demo uses synthetic windows; the first Restore should undo minimize and the next undo the last tile. See window_frames_tests.blood for frame and target assertions.
