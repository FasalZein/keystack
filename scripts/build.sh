#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"

RELEASE_MODE=0
DEV_MODE=0
FAST_MODE=0
UNSIGNED="${SWITCHBLADE_UNSIGNED:-0}"
ONLY_FILES=()

while [ $# -gt 0 ]; do
  case "$1" in
    --release)    RELEASE_MODE=1; shift ;;
    --dev)        DEV_MODE=1; shift ;;
    --fast|--skip-tests) FAST_MODE=1; shift ;;
    --unsigned)   UNSIGNED=1; shift ;;
    --only)
      if [ $# -lt 2 ]; then
        echo "build.sh: --only requires a file path" >&2
        exit 2
      fi
      ONLY_FILES+=("$2")
      shift 2
      ;;
    *)
      echo "usage: scripts/build.sh [--release] [--dev] [--fast|--skip-tests] [--only FILE ...] [--unsigned]" >&2
      exit 2
      ;;
  esac
done

if [ "$RELEASE_MODE" = "1" ] && [ "$DEV_MODE" = "1" ]; then
  echo "build.sh: --release and --dev are mutually exclusive" >&2
  exit 2
fi

. "$ROOT/scripts/toolchain.sh"
if [ ! -x "$BLOOD" ]; then
  echo "build.sh: missing compiler ($BLOOD). Run ./scripts/bootstrap.sh first." >&2
  exit 1
fi
ensure_std_store || { echo "build.sh: stdlib setup failed." >&2; exit 1; }
DB="${BLOOD_DB:-$ROOT/.blood/store}"

# GitHub Actions exports CI=true and runs `build.sh --release --unsigned`, so a CI build gates
# the release on the full suite; a local dev build stays fast unless SWITCHBLADE_RUN_TESTS=1.
if [ -z "${SWITCHBLADE_RUN_TESTS:-}" ]; then
  case "${CI:-}:${GITHUB_ACTIONS:-}" in
    *true*) SWITCHBLADE_RUN_TESTS=1 ;;
    *) SWITCHBLADE_RUN_TESTS=0 ;;
  esac
fi
export SWITCHBLADE_RUN_TESTS

if [ "$FAST_MODE" != "1" ]; then
  COLOR_LINT_BIN="${COLOR_LINT:-$(command -v color-lint 2>/dev/null || true)}"
  if [ -n "$COLOR_LINT_BIN" ] && [ -x "$COLOR_LINT_BIN" ]; then
    "$COLOR_LINT_BIN" audit "$ROOT/src" --allow 0
  fi

  # House style, checked before anything compiles: line budgets, named keys and masks,
  # shared demo gating, and current toolchain docs.
  "$ROOT/scripts/style-lint.sh"
  sh "$ROOT/libs/ui/mac/build-metallib.sh" --check
fi

SIGN_ID=""
if [ "$UNSIGNED" != "1" ]; then
  if [ -n "${SWITCHBLADE_CODESIGN_ID:-}" ]; then
    SIGN_ID="$SWITCHBLADE_CODESIGN_ID"
  else
    ANOMALY_DEV="$(security find-identity -v -p codesigning 2>/dev/null | awk -F'"' '/Apple Development:.*\(5NZ4Q7NXJ4\)/ {print $2; exit}')"
    if [ -n "$ANOMALY_DEV" ]; then
      SIGN_ID="$ANOMALY_DEV"
    elif security find-identity -v -p codesigning 2>/dev/null | grep -Fq '"Switchblade Local Dev"'; then
      SIGN_ID="Switchblade Local Dev"
    fi
  fi
fi

DEFAULT_VER="0.1.0"
if [ -f "$ROOT/VERSION" ]; then
  DEFAULT_VER="$(tr -d '[:space:]' < "$ROOT/VERSION")"
fi
if [ "$DEV_MODE" = "1" ]; then
  APP_BUNDLE_DIR="Switchblade Dev.app"
  BUNDLE_DISPLAY_NAME="Switchblade Dev"
  DEFAULT_EXEC_NAME="switchblade-dev"
  # Unconditional dev bundle identifier so dev & prod TCC/Defaults/LaunchServices never collide.
  BUNDLE_ID="com.anomaly.switchblade.dev"
  URL_SCHEME="switchblade-dev"
else
  # Product name Keystack; the bundle ID and URL scheme keep their Studio values so macOS
  # permissions, defaults and deep links from earlier builds still apply.
  APP_BUNDLE_DIR="Keystack.app"
  BUNDLE_DISPLAY_NAME="Keystack"
  DEFAULT_EXEC_NAME="keystack"
  BUNDLE_ID="local.switchblade.studio"
  URL_SCHEME="switchblade-studio"
fi
EXEC_NAME="${SWITCHBLADE_EXECUTABLE:-$DEFAULT_EXEC_NAME}"
BUNDLE_VER="${SWITCHBLADE_VERSION:-$DEFAULT_VER}"
BUNDLE_CHANNEL="${SWITCHBLADE_BUILD_CHANNEL:-local}"
BUNDLE_BUILD="${SWITCHBLADE_BUILD_NUMBER:-1}"

# Keep src/build_info.blood and Info.plist stamped from the same single source of truth.
"$ROOT/scripts/write-build-info.sh" "$BUNDLE_VER" "$BUNDLE_CHANNEL" "$URL_SCHEME"

export MACOSX_DEPLOYMENT_TARGET="${MACOSX_DEPLOYMENT_TARGET:-15.0}"
# Build the optional macOS 26+ Apple Translation Swift archive (or SDK < 26 stub) before linking.
bash "$ROOT/scripts/build-translate-mac.sh"
# The pinned Blood toolchain synchronizes changed sources during build and test.

if [ "$FAST_MODE" != "1" ] && [ "$SWITCHBLADE_RUN_TESTS" = "1" ]; then
  "$ROOT/scripts/test.sh"
  "$ROOT/scripts/test-mac-host.sh"
fi

APP="$ROOT/.build/$APP_BUNDLE_DIR"
if [ "$DEV_MODE" != "1" ] || [ "$FAST_MODE" != "1" ]; then
  rm -rf "$APP"
fi
BIN="$APP/Contents/MacOS/$EXEC_NAME"
mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Resources"

copy_if_newer() {
  local src="$1" dst="$2"
  if [ ! -f "$dst" ] || [ "$src" -nt "$dst" ]; then
    cp "$src" "$dst"
  fi
}

if [ -f "$ROOT/assets/AppIcon.icns" ]; then
  copy_if_newer "$ROOT/assets/AppIcon.icns" "$APP/Contents/Resources/AppIcon.icns"
fi
if [ -f "$ROOT/assets/Assets.car" ]; then
  copy_if_newer "$ROOT/assets/Assets.car" "$APP/Contents/Resources/Assets.car"
fi
if [ -d "$ROOT/assets/icons" ]; then
  mkdir -p "$APP/Contents/Resources/icons"
  for ic in "$ROOT/assets/icons/"*.png "$ROOT/assets/icons/"*.icns; do
    [ -f "$ic" ] && copy_if_newer "$ic" "$APP/Contents/Resources/icons/$(basename "$ic")"
  done
fi
# Keep diagnostic code and native object caches out of normal builds. Only this invocation
# exposes the marker to the macOS host; KEYSTACK_FRAME_LOG selects an output at run time.
FRAME_MARKER="$ROOT/.build/record-frames.enabled"
if [ "${KEYSTACK_FRAME_RECORDER:-0}" = 1 ]; then
  DB="$ROOT/.blood/frame-store"
  trap 'rm -f "$FRAME_MARKER"' EXIT
  touch "$FRAME_MARKER"
else
  rm -f "$FRAME_MARKER"
fi
# Evict cached FFI C/ObjC objects when native host sources or headers change.
C_STAMP="$DB/objs/.c-stamp"
if [ -d "$DB/objs" ]; then
  if [ ! -f "$C_STAMP" ] || [ -n "$(find "$ROOT/libs/ui" "$ROOT/libs/switchblade_host/mac" -type f \( -name '*.m' -o -name '*.c' -o -name '*.h' -o -name '*.inc' -o -name '*.swift' -o -name '*.metallib' \) -newer "$C_STAMP" -print -quit 2>/dev/null)" ]; then
    rm -f "$DB/objs/"c*.o
  fi
fi

# Keep Blood's sidecar .publish.lock outside the signed .app bundle (codesign rejects unsigned files in Contents/MacOS).
STAGE_BIN="$ROOT/.build/switchblade.stage"
# Keep iterative builds short; optimize across modules for the distributable app.
if [ "$RELEASE_MODE" = "1" ]; then
  "$BLOOD" --db "$DB" build switchblade.main --release --lto full -o "$STAGE_BIN"
else
  "$BLOOD" --db "$DB" build switchblade.main -o "$STAGE_BIN"
fi
if [ -d "$DB/objs" ]; then touch "$C_STAMP"; fi
"$ROOT/src/exthost/build.sh"
bash "$ROOT/scripts/build-authoring.sh" "$APP/Contents/Resources"
install -m755 "$ROOT/.build/exthost/worker-bin" "$APP/Contents/MacOS/keystack-js"
install -m644 "$ROOT/.build/exthost/LICENSE.psychoscript" "$APP/Contents/Resources/"
install -m644 "$ROOT/LICENSE" "$APP/Contents/Resources/LICENSE"
install -m644 "$ROOT/libs/bwasm/LICENSE" "$APP/Contents/Resources/LICENSE.bwasm"
install -m644 "$ROOT/assets/ember/LICENSE" "$APP/Contents/Resources/LICENSE.solar"
install -m644 "$ROOT/libs/ui/mac/LICENSE.control-glass" "$APP/Contents/Resources/LICENSE.bloodcast"
# Linked into the program by the compiler: Blood's own library with its Unicode tables, and AWS-LC.
cat "$(dirname "$BLOOD")/LICENSE" "$(dirname "$BLOOD")/UNICODE-LICENSE.txt" > "$APP/Contents/Resources/LICENSE.blood"
install -m644 "$ROOT/assets/licenses/LICENSE.aws-lc" "$APP/Contents/Resources/LICENSE.aws-lc"
mv -f "$STAGE_BIN" "$BIN"
rm -f "$STAGE_BIN.publish.lock" "$BIN.publish.lock"

# A bare binary can't be added in System Settings → Accessibility; a bundle with an Info.plist can.
cat > "$APP/Contents/Info.plist" <<PLIST
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
  <key>CFBundleIdentifier</key><string>$BUNDLE_ID</string>
  <key>CFBundleName</key><string>$BUNDLE_DISPLAY_NAME</string>
  <key>CFBundleDisplayName</key><string>$BUNDLE_DISPLAY_NAME</string>
  <key>CFBundleExecutable</key><string>$EXEC_NAME</string>
  <key>CFBundleIconFile</key><string>AppIcon</string>
  <key>CFBundleIconName</key><string>AppIcon</string>
  <key>CFBundlePackageType</key><string>APPL</string>
  <key>CFBundleShortVersionString</key><string>$BUNDLE_VER</string>
  <key>CFBundleVersion</key><string>$BUNDLE_BUILD</string>
  <key>KeystackOptimized</key>$([ "$RELEASE_MODE" = 1 ] && echo '<true/>' || echo '<false/>')
  <key>LSMinimumSystemVersion</key><string>15.0</string>
  <key>LSUIElement</key><true/>
  <key>CFBundleURLTypes</key>
  <array>
    <dict>
      <key>CFBundleTypeRole</key><string>Viewer</string>
      <key>CFBundleURLName</key><string>$BUNDLE_ID</string>
      <key>CFBundleURLSchemes</key>
      <array>
        <string>$URL_SCHEME</string>
      </array>
    </dict>
  </array>
  <key>NSHighResolutionCapable</key><true/>
  <key>NSRemindersFullAccessUsageDescription</key><string>Display your Apple Reminders lists and save reminders you review and confirm.</string>
  <key>NSCalendarsFullAccessUsageDescription</key><string>$BUNDLE_DISPLAY_NAME displays and creates calendar events and opens meeting links locally.</string>
  <key>NSCalendarsUsageDescription</key><string>$BUNDLE_DISPLAY_NAME displays and creates calendar events and opens meeting links locally.</string>
  <key>NSCameraUsageDescription</key><string>$BUNDLE_DISPLAY_NAME previews your camera locally in Camera Mirror mode.</string>
  <key>NSAppleEventsUsageDescription</key><string>$BUNDLE_DISPLAY_NAME uses Automation to show Now Playing info from music apps and browsers, list or switch your open browser tabs, save the current page, and run system or media commands you trigger.</string>
  <key>NSBluetoothAlwaysUsageDescription</key><string>$BUNDLE_DISPLAY_NAME lists your paired Bluetooth devices and connects or disconnects them locally.</string>
  <key>NSBluetoothPeripheralUsageDescription</key><string>$BUNDLE_DISPLAY_NAME lists your paired Bluetooth devices and connects or disconnects them locally.</string>
  <key>NSContactsUsageDescription</key><string>$BUNDLE_DISPLAY_NAME searches your contacts and shows upcoming birthdays locally in memory.</string>
</dict>
</plist>
PLIST
if [ "$FAST_MODE" != "1" ]; then
  plutil -lint -s "$APP/Contents/Info.plist"
fi

if [ "$DEV_MODE" = "1" ]; then
  if [ -e "$ROOT/.build/switchblade-dev" ] && [ ! -L "$ROOT/.build/switchblade-dev" ]; then rm -f "$ROOT/.build/switchblade-dev"; fi
  ln -sfn "$APP_BUNDLE_DIR/Contents/MacOS/$EXEC_NAME" "$ROOT/.build/switchblade-dev"
else
  # CLI runs (--demo, --motion-trace, --headless-render) keep using .build/switchblade, now inside the bundle.
  if [ -e "$ROOT/.build/switchblade" ] && [ ! -L "$ROOT/.build/switchblade" ]; then rm -f "$ROOT/.build/switchblade"; fi
  ln -sfn "$APP_BUNDLE_DIR/Contents/MacOS/$EXEC_NAME" "$ROOT/.build/switchblade"
fi

if [ "$UNSIGNED" = "1" ]; then
  echo "build.sh: skipping codesign (--unsigned / SWITCHBLADE_UNSIGNED=1)"
elif [ -n "$SIGN_ID" ] && security find-identity -v -p codesigning 2>/dev/null | grep -Fq "$SIGN_ID"; then
  TS_FLAG="--timestamp"
  if [ "$DEV_MODE" = "1" ] || [ "$BUNDLE_CHANNEL" = "dev" ] || [ "$BUNDLE_CHANNEL" = "local" ]; then TS_FLAG="--timestamp=none"; fi
  codesign --force "$TS_FLAG" --sign "$SIGN_ID" --identifier "$BUNDLE_ID.js" "$APP/Contents/MacOS/keystack-js"
  codesign --force "$TS_FLAG" --entitlements "$ROOT/assets/Switchblade.entitlements" --sign "$SIGN_ID" --identifier "$BUNDLE_ID" "$APP"
  echo "signed $APP ($SIGN_ID, id=$BUNDLE_ID)"
else
  echo "build.sh: no persistent codesign identity found; run ./scripts/bootstrap.sh once so macOS permissions survive rebuilds" >&2
fi
if [ "$FAST_MODE" != "1" ]; then
  BUILT_VER="$("$BIN" --version)"
  if [ "$BUILT_VER" != "keystack $BUNDLE_VER ($BUNDLE_CHANNEL)" ]; then
    echo "build.sh: version mismatch: binary reports '$BUILT_VER', plist has '$BUNDLE_VER' ($BUNDLE_CHANNEL)" >&2
    exit 1
  fi
fi
ls -lh "$BIN"