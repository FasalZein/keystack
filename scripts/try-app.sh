#!/bin/bash
# Package the live launcher beside the installed copy. No signing identity required.
set -euo pipefail
if (( $# < 1 || $# > 2 )); then
  echo 'usage: scripts/try-app.sh DEST_DIR [Keystack.app]' >&2
  exit 2
fi
root=$(cd "$(dirname "$0")/.." && pwd)
. "$root/scripts/lib/app-copy.sh"
src="${2:-$root/.build/Keystack.app}"
mkdir -p "$1"
app="$(cd "$1" && pwd)/Keystack Try.app"
id=local.switchblade.studio.try
app_copy "$src" "$app" 'Keystack Try' "$id" try
mac="$app/Contents/MacOS"
cat > "$mac/try" <<'RUN'
#!/bin/bash
set -euo pipefail
umask 077
export SWITCHBLADE_HOME="${HOME:?}/Library/Application Support/Keystack Try"
export SWITCHBLADE_CONTROL_SOCK="$SWITCHBLADE_HOME/control.sock"
# Keep automatic assistant discovery out of the user's OpenCode config.
export XDG_CONFIG_HOME="$SWITCHBLADE_HOME/config" XDG_STATE_HOME="$SWITCHBLADE_HOME/share"
unset OPENCODE_CONFIG_DIR OPENCODE_URL OPENCODE_SERVER_URL OPENCODE_PASSWORD OPENCODE_SERVER_PASSWORD
[[ ! -L "$SWITCHBLADE_HOME" && ! -L "$XDG_CONFIG_HOME" ]] || exit 1
mkdir -p "$XDG_CONFIG_HOME"
chmod 700 "$SWITCHBLADE_HOME"
settings="$XDG_CONFIG_HOME/overrides.tsv"
[[ ! -L "$settings" && ( ! -e "$settings" || -f "$settings" ) ]] || exit 1
if [[ ! -e "$settings" ]]; then
  # Publish the complete seed once. Keep future choices, including saved history.
  tmp=$(mktemp "$XDG_CONFIG_HOME/first.XXXXXX")
  printf 'ClipCapture\tsession\nQ\t0\nCT\t0\nB\t1\n' > "$tmp"
  ln "$tmp" "$settings" || [[ -f "$settings" ]]
  rm "$tmp"
fi
exec "$(dirname "$0")/keystack" --dev --resident --control-glass --hotkey ctrl+opt+space --socket "$SWITCHBLADE_CONTROL_SOCK"
RUN
chmod +x "$mac/try"
app_sign "$mac/keystack" --identifier "$id"
app_sign "$app" --deep --identifier "$id"
echo "Built $app. Quit Demo before opening Try: both use Control Option Space."
