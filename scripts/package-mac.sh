#!/usr/bin/env bash
# Make Keystack-<version>-macos-arm64.zip and its SHA-256 in OUTDIR (default: .build/alpha), to hand to a friend.
# The version, alpha word included, comes from the file VERSION. Uses the release build in .build, and builds
# one only when there is none. Publishes nothing, opens nothing, needs no signing identity: the app is sealed
# ad hoc, so macOS says "could not verify" (Open Anyway works) and not "damaged" (it does not).
# With --check ZIP it only proves a zip that is already there: notices, private words, seal, Gatekeeper.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
. "$ROOT/scripts/lib/app-copy.sh"
fail() { echo "package-mac.sh: $*" >&2; exit 1; }
CHECK=
if [ "${1:-}" = --check ] && [ $# = 2 ]; then CHECK="$2"; shift 2; fi
case "$#:${1:-}" in 0:* | 1:[!-]*) ;; *) echo "usage: scripts/package-mac.sh [OUTDIR | --check ZIP]" >&2; exit 2 ;; esac
[ "$(uname -s)/$(uname -m)" = Darwin/arm64 ] || fail "needs a Mac with an Apple chip"
SRC="$ROOT/.build/Keystack.app"
VERSION="$(tr -d '[:space:]' < "$ROOT/VERSION")"
plist() { /usr/libexec/PlistBuddy -c "Print :$2" "$1/Contents/Info.plist" 2>/dev/null; }
ZIP="Keystack-$VERSION-macos-arm64.zip"
WORK="$(mktemp -d "${PI_SCRATCH:-${TMPDIR:-/tmp}}/keystack-alpha.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT

# What may be in the app, and what may not.
check_contents() {
  local APP=$1 name word
  for name in LICENSE LICENSE.solar LICENSE.bloodcast LICENSE.bwasm LICENSE.psychoscript LICENSE.blood LICENSE.aws-lc; do
    [ -s "$APP/Contents/Resources/$name" ] || fail "missing notice $name"
  done

  # Nothing of the Mac that built it, in the app and in the two pages beside it. The copyright lines and the project's
  # address name their owner on purpose: only those words are cut out, the rest of their line is looked at.
  {
    find "$APP" -type f -exec strings -a {} +
    cat "$ROOT/docs/ALPHA.md"
    [ ! -f "$ROOT/docs/releases/$VERSION.md" ] || cat "$ROOT/docs/releases/$VERSION.md"
  } | LC_ALL=C sed -E 's,https://github\.com/[A-Za-z0-9._-]+,,g; s,Copyright \(c\) [0-9-]+ [A-Za-z ]+,,g' > "$WORK/strings"
  private=("$HOME" "/Users/$(id -un)" "$ROOT" "$(hostname -s)" "$(scutil --get LocalHostName 2>/dev/null || :)" "$(scutil --get ComputerName 2>/dev/null || :)"
    "$(id -un)" "$(id -F)" "$(git -C "$ROOT" config user.name || :)" "$(git -C "$ROOT" config user.email || :)")
  for word in "${private[@]}"; do
    # A short word would match by chance; the longer forms above hold it anyway.
    [ ${#word} -ge 5 ] || continue
    if grep -iF -- "$word" "$WORK/strings" | head -3 >&2; then fail "the app or its pages hold private words of this Mac (above)"; fi
  done
}

# A copy as a friend's Mac gets it: unpacked, with the mark of a download. Never opened here, and no program of it
# is ever run, not even with --version: macOS would put its question on the screen.
check_marked() {
  local COPY=$1 told
  xattr -r -w com.apple.quarantine "0081;$(printf %x "$(date +%s)");Safari;" "$COPY"
  codesign --verify --deep --strict --verbose=2 "$COPY"
  told="$(spctl -a -vv -t exec "$COPY" 2>&1 || :)"
  echo "$told"
  case "$told" in
    *damaged* | *invalid* | *modified* | *"not signed"*) fail "macOS would call this copy damaged" ;;
    *rejected*) ;;
    *) fail "no clear answer from spctl (is Gatekeeper off on this Mac?)" ;;
  esac
}

if [ -n "$CHECK" ]; then
  [ "$(basename "$CHECK")" = "$ZIP" ] || fail "$CHECK is not $ZIP"
  ditto -x -k "$CHECK" "$WORK/friend"
  COPY="$WORK/friend/Keystack.app"
  [ "$(ls -A "$WORK/friend")" = Keystack.app ] || fail "the zip holds more than the app"
  [ "$(plist "$COPY" KeystackOptimized)" = true ] || fail "the zip holds no release build"
  [ "$(plist "$COPY" CFBundleShortVersionString)" = "$VERSION" ] || fail "the zip holds $(plist "$COPY" CFBundleShortVersionString), VERSION says $VERSION"
  check_contents "$COPY"
  check_marked "$COPY"
  echo "The zip is whole: $CHECK"
  exit
fi

[ -d "$SRC" ] || "$ROOT/scripts/build.sh" --release --unsigned
[ "$(plist "$SRC" KeystackOptimized)" = true ] || fail ".build/Keystack.app is no release build; run ./scripts/build.sh --release --unsigned"
[ "$(plist "$SRC" CFBundleShortVersionString)" = "$VERSION" ] || fail "the app is $(plist "$SRC" CFBundleShortVersionString), VERSION says $VERSION; build again"
mkdir -p "${1:-$ROOT/.build/alpha}"
OUT="$(cd "${1:-$ROOT/.build/alpha}" && pwd)"
APP="$WORK/Keystack.app"
# Without extended attributes: they would travel as extra files.
ditto --norsrc --noextattr --noqtn --noacl "$SRC" "$APP"
check_contents "$APP"

# Inner programs first, then the bundle over everything in it, with the rights build.sh asks for.
ID="$(plist "$APP" CFBundleIdentifier)"
while IFS= read -r -d '' program; do
  [ "$program" = "$APP/Contents/MacOS/$(plist "$APP" CFBundleExecutable)" ] || app_sign "$program" --identifier "$ID.js"
done < <(find "$APP/Contents/MacOS" -type f -print0)
app_sign "$APP" --entitlements "$ROOT/assets/Switchblade.entitlements" --identifier "$ID"

# The same app gives the same zip: files in the order of their names, the time of the commit, no user numbers.
WHEN="$(git -C "$ROOT" log -1 --format=%ct)"
find "$APP" -exec env TZ=UTC touch -h -t "$(date -u -r "$WHEN" +%Y%m%d%H%M.%S)" {} +
(cd "$WORK" && find Keystack.app | LC_ALL=C sort | TZ=UTC zip -q -X -9 -@ "$ZIP")

mkdir "$WORK/friend"
ditto -x -k "$WORK/$ZIP" "$WORK/friend"
COPY="$WORK/friend/Keystack.app"
diff -r "$APP" "$COPY" || fail "the zip changed the app"
# The sealed app has no mark, so this one may say its version.
case "$("$APP/Contents/MacOS/keystack" --version)" in "keystack $VERSION "*) ;; *) fail "the sealed app does not run" ;; esac
check_marked "$COPY"

mv -f "$WORK/$ZIP" "$OUT/$ZIP"
(cd "$OUT" && shasum -a 256 "$ZIP" | tee "$ZIP.sha256")
cp "$ROOT/docs/ALPHA.md" "$OUT/"
ls -lh "$OUT/$ZIP"
echo "Hand over the zip and ALPHA.md. Nothing was published."
