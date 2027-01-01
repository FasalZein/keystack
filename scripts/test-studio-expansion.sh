#!/bin/bash
# Switchblade Studio snippet expansion settings and matching: synthetic buffers, in-memory settings only.
set -euo pipefail
cd "$(dirname "$0")/.."
bin=$(mktemp "${TMPDIR:-/tmp}/studio-expansion-test.XXXXXXXX")
trap 'rm -f "$bin"' EXIT
xcrun clang -std=c23 -fobjc-arc -Wall -Wextra -Werror -Ilibs/switchblade_host/mac \
  tests/studio_expansion_test.m libs/switchblade_host/mac/studio_expansion.m -framework Cocoa -o "$bin"
"$bin"
