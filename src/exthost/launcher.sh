#!/usr/bin/env bash
# A real launcher frame pump, no window or profile. Run after src/exthost/build.sh.
set -euo pipefail
cd "$(dirname "$0")/../.."
dir=$(mktemp -d)
trap 'rm -rf "$dir"' EXIT
cp .build/exthost/worker-bin "$dir/worker"
printf '%s\n' '#!/bin/sh' 'kill -KILL $$' > "$dir/crash"
printf '%s\n' '#!/bin/sh' 'exec /bin/sleep 30' > "$dir/hang"
chmod +x "$dir/crash" "$dir/hang"
export KS_WORKER_TEST_DIR="$dir"
export HOME="$dir" SWITCHBLADE_HOME="$dir/profile"
./scripts/test.sh src/plugins/script_turn_tests.blood
