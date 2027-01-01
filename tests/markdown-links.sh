#!/usr/bin/env bash
# Offline guest comparison after src/exthost/build.sh. Never use the system clipboard.
set -euo pipefail
cd "$(dirname "$0")/.."
dir=$(mktemp -d)
trap 'rm -rf "$dir"' EXIT
cp "${1:-.build/exthost/worker-bin}" "$dir/worker"
export KS_MARKDOWN_TEST_DIR="$dir" HOME="$dir" SWITCHBLADE_HOME="$dir/profile"
./scripts/build-plugin.sh plugins/markdown-link --dev -o "$dir/plugin.wasm"
./scripts/test.sh src/parts/markdown_link_tests.blood
