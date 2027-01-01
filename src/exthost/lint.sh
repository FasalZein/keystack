#!/usr/bin/env bash
# Apply the real house checks to the staged Blood sources (.blood.in in src/
# keeps the launcher's recursive source glob from linking the worker).
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
cd "$root"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
mkdir -p "$tmp"/{src,scripts,libs/gui2/linux}
cp scripts/style-lint.sh "$tmp/scripts/"
ln -s "$root/libs/switchblade_host" "$tmp/libs/switchblade_host"
ln -s "$root/libs/gui2/linux/gui2_linux.h" "$tmp/libs/gui2/linux/gui2_linux.h"
cp src/exthost/supervise.c "$tmp/libs/gui2/linux/"
for f in src/exthost/*.blood.in; do cp "$f" "$tmp/src/$(basename "$f" .in)"; done
"$tmp/scripts/style-lint.sh"
