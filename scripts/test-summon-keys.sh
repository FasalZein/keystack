#!/usr/bin/env bash
# Runs tests/summon_keys_core_test.c against libs/switchblade_host/mac/summon_keys_core.h three
# times: plain -O2, under AddressSanitizer + UndefinedBehaviorSanitizer, and under ThreadSanitizer.
# Pure C, no AppKit: runs on macOS and Linux.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
TMP="$(mktemp -d "${TMPDIR:-/tmp}/summon-keys.XXXXXX")"
trap 'rm -rf "$TMP"' EXIT
CC="${CC:-clang}"
SRC="$ROOT/tests/summon_keys_core_test.c"
WARN=(-std=c11 -Wall -Wextra -Werror -Wshadow -Wconversion -Wno-sign-conversion)

# Each suite is a program of its own, so they are built and run side by side; every one has to end well.
JOBS=()
suite() { # NAME ARGS...: build it, run it
  "$CC" "${@:2}" -o "$TMP/$1"
  "$TMP/$1"
}
suite plain "${WARN[@]}" -O2 -pthread "$SRC" & JOBS+=($!)
if [[ "$(uname -s)" == Darwin ]]; then
  suite hyperkey -fobjc-arc -Wall -Wextra -Werror -I"$ROOT/libs/switchblade_host/mac" -I"$ROOT/libs/ui/mac" \
    -framework Cocoa -framework IOKit "$ROOT/tests/hyperkey_mac_test.m" & JOBS+=($!)
  suite ax-access -fobjc-arc -Wall -Wextra -Werror -I"$ROOT/libs/switchblade_host/mac" -I"$ROOT/libs/ui/mac" \
    -framework Cocoa -framework Carbon -framework ApplicationServices "$ROOT/tests/ax_access_mac_test.m" \
    "$ROOT/libs/switchblade_host/mac/studio_expansion.m" & JOBS+=($!)
fi
suite asan "${WARN[@]}" -O1 -g -pthread -fsanitize=address,undefined -fno-sanitize-recover=all "$SRC" & JOBS+=($!)
suite tsan "${WARN[@]}" -O1 -g -pthread -fsanitize=thread "$SRC" & JOBS+=($!)
bad=0
for job in "${JOBS[@]}"; do wait "$job" || bad=1; done
exit "$bad"
