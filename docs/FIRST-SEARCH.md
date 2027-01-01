# Checking the first file search

Use a release build and a private, offscreen demo daemon. Do not use the
default control socket. Give the daemon and its clients the same empty,
temporary HOME, CFFIXED_USER_HOME and SWITCHBLADE_HOME.

1. Start the monotonic clock immediately before spawning
   `.build/switchblade --demo --headless-daemon --socket "$sock"`.
2. Read one line of stdout. Check that it says ready in Root, headless and demo,
   with the child PID. Stop the first clock here. The daemon prints readiness
   after the first present, not when it binds the socket.
3. Send `{"op":"search","query":"roadmap.md","limit":12}` followed by a newline
   on that socket. Stop the second clock when the reply arrives. Require
   `ok: true` and a first data row of kind `file` titled `roadmap.md`. This
   interval measures a correct answer, not a second picture. Using a separate
   CLI process here would include its launch cost.
4. Use `ctl --socket "$sock" screenshot "$png"`, then `hide`. Verify hidden
   status and sample the process footprint 2.15 seconds after hiding. Send
   `quit`, wait for the child and clean up the temporary home.
5. Discard one warm-up per binary. Alternate old/new then new/old for at least
   six pairs. Compare the PNGs and report paired differences, including the
   number of pairs that improved. On macOS sample `proc_pid_rusage` v4 at
   readiness and at the first result for process-wide instructions. Keep
   wall times separate: scheduling and system caches affect them.

Demo uses six synthetic file entries and nine clips. Passing this check does
**not** measure directory traversal or history decoding. For those paths use
isolated fixtures, keep their size and order fixed across both builds, and
verify the row counts before comparing measurements. Never substitute a live
profile. `--bench-json` measures already-built indexes, search and frame costs;
it is not a startup benchmark.
