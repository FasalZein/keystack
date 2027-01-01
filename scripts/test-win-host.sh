#!/usr/bin/env bash
# Compile and run standalone headless C23 unit tests for libs/switchblade_host/win/.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"

# shellcheck source=scripts/toolchain.sh
. "$ROOT/scripts/toolchain.sh"
if [ ! -x "$BLOOD" ] && [ ! -f "$BLOOD" ]; then
  echo "test-win-host.sh: missing compiler ($BLOOD). Run ./scripts/install-toolchain.sh." >&2
  exit 1
fi
ensure_std_store
native_cc="${BLOOD_CC:-${CC:-clang}}"
if ! command -v "$native_cc" >/dev/null 2>&1 && [ -x '/c/Program Files/LLVM/bin/clang.exe' ]; then
  native_cc='/c/Program Files/LLVM/bin/clang.exe'
fi
if command -v cygpath >/dev/null 2>&1 && [[ "$native_cc" == *:* ]]; then
  native_cc="$(cygpath -u "$native_cc")"
fi
CC="$native_cc" bash scripts/test-native.sh
exec "$BLOOD" run tools/test_host.blood -- win "$@"
