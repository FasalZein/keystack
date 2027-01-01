#!/bin/bash
# Launcher focus hand-back. Never orders a window on screen.
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p .build
flags=(-std=c23 -fobjc-arc -Wall -Wextra -Werror)
xcrun clang "${flags[@]}" -framework Cocoa -framework Metal -framework QuartzCore -framework MetalKit -framework Carbon \
  -framework CoreText -framework UniformTypeIdentifiers -framework IOKit -framework IOSurface -framework ApplicationServices \
  tests/shell_focus_mac.m libs/ui/mac/shell_mac.m libs/ui/mac/metal_mac.m libs/ui/mac/a11y_mac.m -o .build/shell_focus_mac
.build/shell_focus_mac
