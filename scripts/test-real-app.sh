#!/bin/bash
# Offscreen except for --with-focus, which requires a person at the keyboard.
# Never synthesise a global key or address an existing launcher.
set -euo pipefail
cd "$(dirname "$0")/.."
. scripts/lib/app-copy.sh
[[ $(uname -s) == Darwin ]] || { echo 'requires macOS' >&2; exit 2; }
[[ $# == 0 || ( $# == 1 && $1 == --with-focus ) ]] || { echo "usage: $0 [--with-focus]" >&2; exit 2; }
[[ -x .build/Keystack.app/Contents/MacOS/keystack ]] || { echo 'run ./scripts/build.sh first' >&2; exit 2; }
umask 077
work=$(mktemp -d "${PI_SCRATCH:-${TMPDIR:-/tmp}}/ks-frames.XXXXXX")
# Keep sockaddr_un short even when TMPDIR is deep.
ipc=$(mktemp -d /tmp/ks-frames.XXXXXX)
pid=
sock=$ipc/test.sock
ctl() { "$bin" ctl --socket "$sock" "$@"; }
stop() {
    if [[ -n $pid ]]; then
        if kill -0 "$pid" 2>/dev/null; then
            if [[ -S $sock ]]; then ctl quit >/dev/null 2>&1 || :; fi
            local limit=$((SECONDS + 5))
            while kill -0 "$pid" 2>/dev/null && (( SECONDS < limit )); do sleep .05; done
            kill "$pid" 2>/dev/null || :
        fi
        wait "$pid" || :
        pid=
    fi
}
cleanup() { stop; rm -rf -- "$work" "$ipc"; }
trap cleanup EXIT
trap 'exit 130' INT TERM
export HOME="$work/home" SWITCHBLADE_HOME="$work/store" SWITCHBLADE_CONTROL_SOCK="$sock"
mkdir "$HOME" "$SWITCHBLADE_HOME"
name="Keystack Frames $$"
app="$work/$name.app"
bin="$app/Contents/MacOS/keystack"
app_copy .build/Keystack.app "$app" "$name" "local.keystack.frames.$$"
app_sign "$app" --deep

visible() { ctl status | grep -q '"visible":'"$1"; }
ready() {
    local limit=$((SECONDS + 20))
    until [[ -S $sock ]] && ctl status | grep -q '"demo":true'; do
        kill -0 "$pid" && (( SECONDS < limit )) || { echo 'isolated demo failed to start' >&2; return 1; }
        sleep .05
    done
}
"$bin" --demo --headless-daemon --socket "$sock" >"$work/daemon.log" 2>&1 &
pid=$!
ready
ctl status | grep -q '"headless":true'
ctl hide >/dev/null
visible false
ctl show >/dev/null
visible true
ctl inspect >"$work/root.json"
grep -q '"mode":"root"' "$work/root.json"
echo 'PASS demo socket: hide, show and inspect'
stop

# This runs the built app's presenter and host wheel decoder, not a series of
# inspect calls (which would encode previews and miss intervening frames).
proof=$work/settings.png
SB_PROOF_FRAMES=1 "$bin" window --demo --render "$proof" || { [[ ! -f $proof.frames ]] || grep '^FAIL' "$proof.frames"; exit 1; }
[[ -s $proof ]]
awk '/^frame / { if ($2 != ++n || substr($3,7) != substr($4,7)) exit 1; print }
     /^wheel / { if ($2 < 0 && $4 > $3) down++; if ($2 > 0 && $4 < $3) up++; print }
     END { if (n < 9 || !down || !up) exit 1 }' "$proof.frames"
echo 'PASS presented pages and wheel in both directions'

if [[ $# == 0 ]]; then echo 'SKIP global shortcut and focus (requires --with-focus)'; exit 0; fi
# A real registration can fail if another app owns the chord. Do not ask
# anyone to press it until the demo itself reports successful registration.
sock=$ipc/focus.sock
export SWITCHBLADE_CONTROL_SOCK="$sock"
former=$(lsappinfo front)
[[ -n $former ]]
"$bin" --demo --hidden --resident --hotkey ctrl+opt+shift+space --socket "$sock" >"$work/focus.log" 2>&1 &
pid=$!
ready
visible false
ctl logs --limit 100 | grep -F 'hotkey = ctrl+opt+shift+space' >/dev/null || { echo 'demo shortcut unavailable' >&2; exit 1; }
[[ $(lsappinfo front) == "$former" ]]
for want in true false; do
    echo "Press Control+Option+Shift+Space once (waiting for visible=$want)."
    limit=$((SECONDS + 30))
    until visible "$want"; do (( SECONDS < limit )) || exit 1; sleep .1; done
    limit=$((SECONDS + 5))
    if [[ $want == true ]]; then
        until lsappinfo info -only pid "$(lsappinfo front)" | grep -Eq "[^0-9]$pid$"; do (( SECONDS < limit )) || exit 1; sleep .05; done
    else
        until [[ $(lsappinfo front) == "$former" ]]; do (( SECONDS < limit )) || exit 1; sleep .05; done
    fi
done
echo 'PASS registered shortcut, focus and hand-back'
