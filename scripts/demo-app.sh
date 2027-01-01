#!/usr/bin/env bash
# Turn .build/Keystack.app (or the app given as the second argument) into "Keystack Demo.app": a
# double-click demo with made-up data, a Dock icon, its own hotkey and its own home, that stays open
# when another app takes the focus. It never reads the real profile.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
. "$ROOT/scripts/lib/app-copy.sh"
if [ $# -lt 1 ] || [ $# -gt 2 ]; then
  echo "usage: scripts/demo-app.sh DEST_DIR [Keystack.app]" >&2
  exit 2
fi
SRC="${2:-$ROOT/.build/Keystack.app}"
APP="$1/Keystack Demo.app"
ID=local.switchblade.studio.demo
if [ -e "$APP" ]; then echo "demo-app.sh: $APP exists; pick another folder" >&2; exit 1; fi
mkdir -p "$1"
app_copy "$SRC" "$APP" 'Keystack Demo' "$ID" demo
cat > "$APP/Contents/MacOS/demo" <<'RUN'
#!/bin/bash
export SWITCHBLADE_HOME="${TMPDIR:-/tmp}/keystack-demo-home"
mkdir -p "$SWITCHBLADE_HOME"
exec "$(dirname "$0")/keystack" --demo --control-glass --pin-dev --hotkey ctrl+opt+space --socket "$SWITCHBLADE_HOME/demo.sock" "$@"
RUN
chmod 755 "$APP/Contents/MacOS/demo"
app_sign "$APP" --deep --identifier "$ID"
echo "built $APP (open it by double-click; Ctrl+Option+Space shows and hides it)"
