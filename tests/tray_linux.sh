#!/usr/bin/env bash
# After scripts/build-linux.sh. Needs dbus-daemon and GIO headers only for the test panel.
# SB_LINUX_OUT=<dir> scripts/linux-container.sh --exec bash tests/tray_linux.sh /out
# Use an image with dbus-daemon, or install it in that temporary container first.
set -euo pipefail
cd "$(dirname "$0")/.."
out="${1:-.build/tray-proof}"
mkdir -p "$out"
out="$(realpath "$out")"
tmp=$(mktemp -d)
export HOME="$tmp" SWITCHBLADE_HOME="$tmp/profile" XDG_RUNTIME_DIR="$tmp"
unset DBUS_SESSION_BUS_ADDRESS SWITCHBLADE_CONTROL_SOCK
app="$PWD/.build/switchblade"
sock="$tmp/ctl.sock"
ctl() { timeout 8 "$app" ctl --socket "$sock" "$@"; }
cleanup() {
    if [[ -n "${pid:-}" ]]; then
        ctl quit || kill "$pid" 2>/dev/null || true
        wait "$pid" || true
    fi
    rm -rf "$tmp"
}
trap cleanup EXIT

cc -Wall -Wextra -Werror tests/tray_linux_test.c -Ilibs/gui2/linux -Ilibs/ui/mac \
    libs/ui/.build/linux/{libgui2linux,libwgpu_native}.a \
    $(pkg-config --cflags --libs gio-2.0 cairo libpng harfbuzz fontconfig freetype2 wayland-client xkbcommon xcb) \
    -lm -ldl -pthread -o .build/tray-test
.build/tray-test --demo
"$app" --doctor | grep -F 'no session bus'
dbus-run-session -- "$app" --doctor | grep -F 'no StatusNotifierWatcher'
dbus-run-session -- .build/tray-test --demo
# Exercise the package layout without installing it or resolving relative to the checkout.
install -Dm755 .build/tray-test "$tmp/usr/bin/keystack"
install -Dm644 assets/icons/keystack-symbolic.svg "$tmp/usr/share/icons/hicolor/scalable/status/keystack-symbolic.svg"
(cd / && dbus-run-session -- "$tmp/usr/bin/keystack" --demo)

# The demo app doesn't own a real tray. Its switch records intent, not whether a panel exists.
"$app" --demo --headless-daemon --socket "$sock" & pid=$!
timeout 12 bash -c 'until [[ -S "$1" ]]; do sleep 0.05; done' bash "$sock"
for state in off on; do
    checked=false
    if [[ $state == on ]]; then
        ctl run cmd:toggle_menu_bar_icon
        checked=true
    fi
    ctl mode settings
    ctl inspect > "$out/$state.json"
    grep -Eq '"ref":"setting:menu_bar_icon"[^}]*"checked":'"$checked" "$out/$state.json"
    grep -Fq '"audit_warnings":[]' "$out/$state.json"
    ctl screenshot "$out/$state.png" | grep -F '"warnings":[]'
done
