#!/usr/bin/env bash
# Disposable test root also bounds the crash-test children.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d "${PI_SCRATCH:-${RUNNER_TEMP:-${TMPDIR:-/tmp}}}/sb-clean.XXXXXXXX")
trap 'rm -rf "$work"' EXIT
xcrun clang -Wall -Wextra -Werror -fobjc-arc -framework Cocoa -x objective-c \
  libs/switchblade_host/mac/storage_rules_tests.h -o "$work/check"
PI_SCRATCH="$work" "$work/check"
