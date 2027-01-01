#!/bin/bash
# Switchblade Studio process observation and stop: synthetic processes, mock stop, own loopback listener.
set -euo pipefail
cd "$(dirname "$0")/.."
bin=$(mktemp "${TMPDIR:-/tmp}/studio-process-test.XXXXXXXX")
trap 'rm -f "$bin"' EXIT
xcrun clang -std=c23 -fobjc-arc -Wall -Wextra -Werror -Ilibs/switchblade_host/mac \
  tests/studio_process_test.m libs/switchblade_host/mac/studio_process.m \
  libs/switchblade_host/mac/studio_process_stop.m -framework Cocoa -o "$bin"
"$bin"
xcrun clang -std=c23 -fobjc-arc -Wall -Wextra -Werror -Ilibs/switchblade_host/mac \
  tests/proc_facts_mac_test.m libs/switchblade_host/mac/studio_process.m \
  libs/switchblade_host/mac/studio_process_stop.m -framework Cocoa -o "$bin"
"$bin"
