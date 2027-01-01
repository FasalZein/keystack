#!/usr/bin/env bash
# macOS only. A hidden live app counts a made-up home: the page has words or rows
# at every look, and rows once it is counted. Nothing of the real home is read.
set -euo pipefail
bin=${1:-.build/switchblade}
out=${2:-${PI_SCRATCH:-${TMPDIR:-/tmp}}}
[[ $(uname) == Darwin && -x "$bin" ]] || exit 2
umask 077
w=$(mktemp -d "${PI_SCRATCH:-${TMPDIR:-/tmp}}/storage-live.XXXXXX")
s=$(mktemp -d /tmp/ks-sl.XXXXXX)
ctl() { "$bin" ctl --socket "$s/ctl" "$@"; }
trap 'ctl quit >/dev/null 2>&1 || kill "$pid" 2>/dev/null || true; wait "$pid" 2>/dev/null || true; rm -rf "$w" "$s"' EXIT
trap 'echo "storage-live-flow failed at line $LINENO" >&2' ERR
pid=
mkdir -p "$w/home/unit" "$w/try/config"
for i in {1..60}; do mkdir -p "$w/home/unit/d$i"; for j in {1..50}; do echo "$i $j" > "$w/home/unit/d$i/f$j"; done; done
for t in Movies Projects Pictures; do mkdir "$w/home/$t"; for k in {1..20}; do cp -cR "$w/home/unit" "$w/home/$t/u$k"; done; done
printf 'V\t0\nQ\t0\nB\t0\n' > "$w/try/config/overrides.tsv"
env -i HOME="$w/home" CFFIXED_USER_HOME="$w/home" SWITCHBLADE_HOME="$w/try" OPENCODE_URL=http://127.0.0.1:1 PATH=/usr/bin:/bin TMPDIR="$w/" \
  "$bin" --hidden --resident --dev --allow-private --hotkey ctrl+opt+shift+f10 --socket "$s/ctl" --root "$w/home/unit" > "$w/log" 2>&1 &
pid=$!
for _ in {1..200}; do [[ -S $s/ctl ]] && break; kill -0 "$pid"; sleep .1; done
ctl status | jq -e '.data | .running and (.demo or .visible | not)' >/dev/null
ctl mode storage >/dev/null
for i in {1..300}; do
  ctl inspect > "$w/page"
  note=$(jq -r '[.. | objects | select(.ref_id? == "storage:note" or .ref? == "storage:note" or .id? == "storage:note") | .label] | first // ""' "$w/page")
  rows=$(jq '[.. | objects | select(.role? == "list_row" or .role? == "ListRow" or .role? == "row")] | length' "$w/page")
  [[ -n $note || $rows -gt 0 ]] || { echo "empty page at look $i"; exit 1; }
  (( i <= 5 )) && echo "look $i: $rows rows, note: $note"
  [[ -s $w/try/share/storage-v1.index ]] && break
done
[[ -s $w/try/share/storage-v1.index && $rows -ge 4 ]]
ctl screenshot "$out/live-home.png" >/dev/null
echo 'storage-live-flow: ok'
