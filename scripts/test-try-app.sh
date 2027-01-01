#!/bin/bash
# Exercise the packaged entry point without opening a window or reading user data.
set -euo pipefail
cd "$(dirname "$0")/.."
W=$(mktemp -d "${PI_SCRATCH:-$TMPDIR}/try.XXXXXX")
trap 'rm -rf "$W"' EXIT
export HOME="$W/home"
export SWITCHBLADE_HOME="$HOME/.switchblade-studio"
mkdir -p "$HOME/.config/switchblade" "$HOME/.local/share/switchblade" "$SWITCHBLADE_HOME"
for path in .config/switchblade .local/share/switchblade .switchblade-studio; do
  echo sentinel > "$HOME/$path/keep"
done
snapshot() { (cd "$HOME" && find .config .local .switchblade-studio -type f -exec cksum {} + | sort); }
snapshot > "$W/before"
scripts/try-app.sh "$W" "${1:-.build/Keystack.app}"
app="$W/Keystack Try.app"
plist="$app/Contents/Info.plist"
[[ $(plutil -extract CFBundleIdentifier raw "$plist") == local.switchblade.studio.try ]]
! plutil -extract CFBundleURLTypes xml1 -o - "$plist" >/dev/null 2>&1 || exit 1
codesign --verify --deep --strict "$app"
mac="$app/Contents/MacOS"
# Intercept exec in this temporary copy, after verifying the unmodified signature.
rm "$mac/keystack"
printf '%s\n' '#!/bin/bash' 'echo "$SWITCHBLADE_HOME"' 'echo "$*"' > "$mac/keystack"
chmod +x "$mac/keystack"
profile="$HOME/Library/Application Support/Keystack Try"
entry="$mac/$(plutil -extract CFBundleExecutable raw "$plist")"
[[ $("$entry") == "$profile"$'\n'"--dev --resident --control-glass --hotkey ctrl+opt+space --socket $profile/control.sock" ]]
[[ $(stat -f %Lp "$profile") == 700 ]]
grep -qx $'ClipCapture\tsession' "$profile/config/overrides.tsv"
printf 'ClipCapture\ttext\n' > "$profile/config/overrides.tsv"
"$entry" >/dev/null
grep -qx $'ClipCapture\ttext' "$profile/config/overrides.tsv"
snapshot > "$W/after"
diff -u "$W/before" "$W/after"
echo 'Try: private profile, first and repeat start, unchanged neighbours'
