#!/usr/bin/env bash
# Headless C fixtures. WIC uses stand-ins, so it runs even without Windows.
set -euo pipefail
cd "$(dirname "$0")/.."
work="$(mktemp -d "${RUNNER_TEMP:-${TMPDIR:-/tmp}}/sb-native.XXXXXX")"
trap 'rm -rf "$work"' EXIT

flags=(-std=c11 -Wall -Wextra -Werror)
tests=(updater_digest watch_records wic_frame clip_file_uri key_console clip_fallback clip_drive)
suffix=
case "$(uname -s)" in
  Linux) tests+=(cmdline_linux host_parity_linux); flags+=(-Ilibs/gui2/linux) ;;
  Darwin)
    tests+=(host_parity_linux)
    ./scripts/test-storage-cleaning.sh
    ;;
  MINGW*|MSYS*|CYGWIN*) suffix=.exe; flags+=(-D_CRT_SECURE_NO_WARNINGS -fuse-ld=lld) ;;
esac
for test in "${tests[@]}"; do
  echo "=== ${test}_test ==="
  if [ "$test" = host_parity_linux ] && [ "$(uname -s)" = Linux ]; then
    "${CC:-clang}" "${flags[@]}" "tests/${test}_test.c" -o "$work/$test$suffix" -ldl -pthread
  else
    "${CC:-clang}" "${flags[@]}" "tests/${test}_test.c" -o "$work/$test$suffix"
  fi
  "$work/$test$suffix"
done
