#!/bin/bash
# Keep the demo visible and explain what a live action would do.
set -euo pipefail
cd "$(dirname "$0")/.."
bin=.build/switchblade
proof="${1:-.build/proof/live-app}"
mkdir -p "$proof"
w=$(mktemp -d /tmp/ks-demo.XXXXXX)
export HOME="$w" SWITCHBLADE_HOME="$w/store" SWITCHBLADE_CONTROL_SOCK="$w/ctl"
ctl() { "$bin" ctl --socket "$w/ctl" "$@"; }
"$bin" --demo --headless-daemon --socket "$w/ctl" > "$w/log" 2>&1 &
pid=$!
cleanup() {
  ctl quit >/dev/null 2>&1 || kill "$pid" 2>/dev/null || true
  wait "$pid" || true
  rm -rf "$w"
}
trap cleanup EXIT
for i in {1..200}; do [[ -S $w/ctl ]] && break; kill -0 "$pid"; sleep .1; done
ctl status | jq -e '.data.demo and .data.headless'
check() {
  ctl run "$1" | jq -e '.data.visible'
  ctl inspect | jq -e --arg prefix "$2" '.data.toast | startswith($prefix)'
  ctl screenshot "$proof/$3.png" >/dev/null
  test -s "$proof/$3.png"
  echo "$2"
}
check Safari 'Demo: would open Safari' open
check '23+19' 'Demo: would copy' copy
check 'https://example.org' 'Demo: would open' address
