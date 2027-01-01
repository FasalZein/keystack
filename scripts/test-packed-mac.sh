#!/usr/bin/env bash
# macOS only. Start the app out of a packed zip, as a friend's first start: an empty home, no window, no focus.
# The copy carries no download mark (macOS would ask on the screen). Reads no clipboard and nothing of the real home.
set -euo pipefail
ZIP="${1:?usage: scripts/test-packed-mac.sh ZIP}"
umask 077
W="$(mktemp -d "${PI_SCRATCH:-${TMPDIR:-/tmp}}/packed.XXXXXX")"
S="$(mktemp -d /tmp/ks-packed.XXXXXX)" # a socket path has room for 104 bytes only
pid=
cleanup() {
  if [ -n "$pid" ]; then kill "$pid" 2>/dev/null || :; wait "$pid" 2>/dev/null || :; fi
  rm -rf "$W" "$S"
}
trap cleanup EXIT
trap 'echo "test-packed-mac.sh failed at line $LINENO" >&2; tail -5 "$W/log" >&2 2>/dev/null || :' ERR
ditto -x -k "$ZIP" "$W/app"
APP="$W/app/Keystack.app"
BIN="$APP/Contents/MacOS/keystack"
# Counted, not "grep -q": with pipefail an early end of grep would read as "no mark". ditto hands the mark of a zip on.
MARKS="$(xattr -r "$W/app")" # a failure ends the script here
MARKS="$(grep -c com.apple.quarantine <<< "$MARKS" || :)"
[ "$MARKS" = 0 ] || { echo "the zip carries a download mark; not started" >&2; trap - ERR; exit 1; }
VERSION="$(/usr/libexec/PlistBuddy -c 'Print :CFBundleShortVersionString' "$APP/Contents/Info.plist")"
H="$W/home"
mkdir -p "$H/Documents" "$H/.switchblade-studio/config"
# The one thing set before the first start: clipboard history off, so the owner's clipboard is not read.
printf 'V\t0\n' > "$H/.switchblade-studio/config/overrides.tsv"
clean() { env -i HOME="$H" CFFIXED_USER_HOME="$H" PATH=/usr/bin:/bin TMPDIR="$W/" "$@"; }
ctl() { clean "$BIN" ctl --socket "$S/ctl" "$@"; }
clean "$BIN" --hidden --resident --dev --allow-private --hotkey ctrl+opt+shift+f11 --socket "$S/ctl" --root "$H/Documents" > "$W/log" 2>&1 &
pid=$!
for _ in {1..200}; do [ -S "$S/ctl" ] && break; kill -0 "$pid"; sleep .1; done
ctl status | tee "$W/status" | jq -e --arg v "$VERSION" '.data | .version == $v and .running and (.demo or .visible | not) and .apps > 0 and .clipboard_count == 0'
ctl search '12*7' | jq -e 'any(.data[]; .copy_text == "84")'
ctl quit > /dev/null
code=0
wait "$pid" || code=$?
pid=
[ "$code" = 0 ] || { echo "the app ended with code $code" >&2; exit 1; }
# A first start leaves one folder in the home, and nothing beside it.
(cd "$H" && find . -mindepth 1 -maxdepth 1 | sort) | diff - <(printf '%s\n' ./.switchblade-studio ./Documents)
echo "Keystack $VERSION started in an empty home, answered, and ended with code 0"
