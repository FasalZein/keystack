#!/usr/bin/env bash
# Headless differential check against analytically known presentation gaps and percentiles.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
. "$ROOT/scripts/toolchain.sh"
ensure_std_store
tmp="$(mktemp -d "${TMPDIR:-/tmp}/keystack-frames.XXXXXXXX")"
trap 'rm -f "$tmp/fixture" "$tmp/frames.csv" "$tmp/summary"; rmdir "$tmp"' EXIT
xcrun clang -std=c23 -Wall -Wextra -Werror -fobjc-arc tests/frame_recorder_mac.m \
    -framework Foundation -framework QuartzCore -framework Metal -o "$tmp/fixture"
KEYSTACK_FRAME_LOG="$tmp/frames.csv" "$tmp/fixture"
if grep -Eq '88776655|99887766' "$tmp/frames.csv"; then echo 'unexpected event payload' >&2; exit 1; fi
"$BLOOD" run tools/frame_summary.blood -- "$tmp/frames.csv" > "$tmp/summary"
grep -Fq 'missing submissions=1;' "$tmp/summary"
grep -Fx 'key 100 100 50000 95000 99000 90 0 0 201000 0 0 0 100 100 300 25 94500' "$tmp/summary"
grep -Fx 'summon 1 1 10000 10000 10000 1 0 0 0 0 0 1 100 100 300 25 9500' "$tmp/summary"
grep -Fx 'arrow 1 1 5000 5000 5000 0 2 24999 24999 0 0 1 100 100 300 25 4500' "$tmp/summary"
grep -Fx 'scroll 1 1 8000 8000 8000 0 0 0 25001 1 1 1 100 100 300 25 7500' "$tmp/summary"
grep -Fx 'other 1 0 - - - 0 0 0 16000 0 0 0 - - 300 25 8500' "$tmp/summary"
