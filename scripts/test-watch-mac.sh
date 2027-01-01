#!/bin/bash
# Application catalog watcher on synthetic folders (tests/watch_mac_test.m), and proof that the
# production object imports no FSEvents stream symbol.
set -euo pipefail
cd "$(dirname "$0")/.."
dir=$(mktemp -d "${TMPDIR:-/tmp}/watch-mac-test.XXXXXXXX")
trap 'rm -rf "$dir"' EXIT
flags=(-std=c23 -fobjc-arc -Wall -Wextra -Werror -Ilibs/switchblade_host/mac -Ilibs/ui/mac)
xcrun clang "${flags[@]}" -c libs/switchblade_host/mac/watch_mac.m -o "$dir/watch_mac.o"
if nm -u "$dir/watch_mac.o" | grep -E 'FSEvent' ; then
  echo "FAIL: watch_mac.o imports FSEvents symbols" >&2
  exit 1
fi
xcrun clang "${flags[@]}" -DSWITCHBLADE_WATCH_TEST \
  tests/watch_mac_test.m libs/switchblade_host/mac/watch_mac.m -framework Cocoa -o "$dir/watch-mac-test"
"$dir/watch-mac-test"
