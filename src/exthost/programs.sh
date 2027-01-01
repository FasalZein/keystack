#!/usr/bin/env bash
# Keep the positive example under a private tree, not a world-writable temp directory.
set -euo pipefail
cd "$(dirname "$0")/../.."
dir=$(mktemp -d "${PI_SCRATCH:-$PWD/.build}/programs.XXXXXX")
trap 'rm -rf "$dir"' EXIT
mkdir "$dir/private" "$dir/writable"
for file in private/tool writable/tool writable-file not-executable original; do cp /usr/bin/wc "$dir/$file"; done
chmod 755 "$dir/private/tool" "$dir/writable/tool" "$dir/original"
chmod 777 "$dir/writable" "$dir/writable-file"
chmod 600 "$dir/not-executable"
ln -s /bin/sh "$dir/symlink"
ln -s private "$dir/parent-link"
ln "$dir/original" "$dir/hardlink"
printf '%s\n' '#!/bin/sh' 'exit 1' > "$dir/script"
chmod 755 "$dir/script"
cp /usr/bin/wc "$dir/large"
dd if=/dev/zero bs=1 count=1 seek=104857599 of="$dir/large" conv=notrunc 2>/dev/null
chmod 755 "$dir/large"
export KS_PROGRAM_FIXTURES="$dir"
export HOME="$dir" SWITCHBLADE_HOME="$dir/profile"
rc=0
./scripts/test.sh src/plugins/plugin_program_tests.blood "$@" || rc=$?
printf 'Ranked with a 100 MiB program: '; head -1 "$dir/elapsed"
exit "$rc"
