# Root phrase checks

Use only an isolated demo and an unused control socket. Build the current launcher, then from the repo root:

```sh
bin="$PWD/.build/switchblade"
export HOME="$(mktemp -d)"; export SWITCHBLADE_HOME="$HOME"
sock="/tmp/keystack-phrases-$$.sock"
"$bin" --demo --headless-daemon --socket "$sock" & pid=$!
ctl() { "$bin" ctl --socket "$sock" "$@"; }
# Wait for the daemon's ready banner, then repeat for the queries below.
q='remind me on march 3 at noon to renew'
ctl search "$q"
"$bin" --demo --headless-query "$q" --headless-render "$HOME/answer.png"
# Activate a reminder and confirm the named countdown in Timers.
ctl run "$q"
ctl mode timers
ctl screenshot "$HOME/started.png"
ctl quit
wait "$pid"
```

Read the matching row's title, subtitle and copy_text. A search alone must never start a timer.

| Query | Expected |
| --- | --- |
| 10 minute timer | 10m |
| 90 min, 90m or 400s | Timer offer after any duration conversion |
| remind me in 20 minutes to call | 20m, call |
| remind me to call mom at 5pm / remind me at 5pm to call mom | Same next 17:00, call mom |
| alarm 7am | Next 07:00 |
| remind me friday to pay rent | Friday 09:00, pay rent |
| remind me on march 3 at noon to renew | March 3, 12:00, renew |
| base64 hello | aGVsbG8= |
| hello world in snake case | hello_world |
| lorem ipsum 3 | Three paragraphs separated by blank lines in copy_text |
| #ff8800 to hsl | hsl(32, 100%, 50%) as both answer and copy text |
| meaning of serendipity / serendipity meaning | Same local definition as define serendipity |
