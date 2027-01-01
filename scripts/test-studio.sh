#!/bin/bash
# Offscreen macOS menu, focus and retained native services.
set -euo pipefail
cd "$(dirname "$0")/.."
./scripts/test-studio-inspector.sh
./scripts/test-studio-window.sh
./scripts/test-studio-process.sh
./scripts/test-studio-expansion.sh
