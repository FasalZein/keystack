#!/usr/bin/env bash
# The parts of scripts/linux-vm-parts.sh with made-up commands. Needs GNU timeout and tail (Linux, or Nix on a Mac).
set -euo pipefail
cd "$(dirname "$0")/.."
RESULTS=$(mktemp -d)
trap 'rm -rf "$RESULTS"' EXIT
. scripts/linux-vm-parts.sh
# A process that ends while its memory is read must not end the run.
cat() { command cat "$@"; [[ $1 != /proc/* ]]; }
free_gb() { cat "$RESULTS/free"; }
fail() { echo "linux-vm-parts: $*" >&2; exit 1; }
row() { cut -f"$2" "$RESULTS/$1.result"; }

echo 40 > "$RESULTS/free"
printf '%s\n' green red slow left > "$RESULTS/plan"
part green bash -c 'echo "ok listed=0 picked=3 executed=3 passed=3 failed=0 skipped=0"' >/dev/null
part red bash -c 'echo "listed=0 picked=3 executed=3 passed=1 failed=2 skipped=0"; exit 1' >/dev/null
VM_PART_SECONDS=1 part slow sleep 20 >/dev/null
[[ $(row green 2) == ok && $(row green 5) == '3 0' ]] || fail 'a green part'
[[ $(row red 2) == 'RED (exit 1)' && $(row red 5) == '1 2' ]] || fail 'a red part'
[[ $(row slow 2) == 'RED (time limit)' ]] || fail 'a part past its time'
part_ok green && ! part_ok red && part_done red && ! part_done left || fail 'what is done'
if table=$(parts_table "$RESULTS"); then fail 'a red run ended green'; fi
[[ $(grep -c . <<< "$table") == 5 && $table == *left*'not run'* ]] || fail "the table: $table"

# The disk fills while a part runs: the part and its children end, it has no result, the run stops.
code=0
(sleep 2; echo 1 > "$RESULTS/free") &
(part left bash -c 'sleep 77 & wait') >/dev/null 2>&1 || code=$?
[[ $code == 3 ]] || fail "a full disk ended with $code"
! part_done left || fail 'a part cut off by the disk has a result'
grep -q '^Stopped: .* 1 GB free' "$RESULTS/stopped" || fail 'no sentence about the disk'
! pgrep -f 'sleep 77' >/dev/null || fail 'a child went on'
# Not started either on a disk that is low from the start.
code=0
(part left true) >/dev/null 2>&1 || code=$?
[[ $code == 3 ]] || fail 'started on a low disk'

rm "$RESULTS/stopped"
echo 40 > "$RESULTS/free"
printf '%s\n' green > "$RESULTS/plan"
parts_table "$RESULTS" >/dev/null || fail 'a green run ended red'
echo 'linux-vm-parts: ok'
