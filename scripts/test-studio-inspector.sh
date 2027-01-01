#!/bin/bash
# Offscreen Keystack menu and name sidecar on synthetic data.
set -euo pipefail
cd "$(dirname "$0")/.."
d=libs/switchblade_host/mac
bin=$(mktemp "${TMPDIR:-/tmp}/studio-inspector-test.XXXXXXXX")
trap 'rm -f "$bin"' EXIT
xcrun clang -std=c23 -fobjc-arc -Wall -Wextra -Werror -I"$d" -framework Cocoa \
  tests/studio_inspector_test.m "$d"/studio_inspector_{menu,model}.m "$d"/studio_menu.m "$d"/studio_context.m -o "$bin"
"$bin" "$@"
