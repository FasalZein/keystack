#!/usr/bin/env bash
# Offscreen checks for ordered local fallbacks, file types and short queries (macOS demo catalog).
set -euo pipefail
bin=${1:-./.build/switchblade}
out=${2:-.build/proof/finds}
mkdir -p "$out"
root=$(mktemp -d "${PI_SCRATCH:-${TMPDIR:-/tmp}}/ks-finds.XXXXXXXX")
export HOME="$root" SWITCHBLADE_HOME="$root/profile" SWITCHBLADE_CONTROL_SOCK="/tmp/$(basename "$root").sock"
[[ ! -e "$SWITCHBLADE_CONTROL_SOCK" ]]
mkfifo "$root/ready"
"$bin" --demo --headless-daemon --socket "$SWITCHBLADE_CONTROL_SOCK" --fallbacks cmd:dictionary,cmd:search_files,g >"$root/ready" &
daemon=$!
cleanup() {
  if [[ -n $daemon ]]; then
    kill "$daemon" 2>/dev/null || true
    wait "$daemon" 2>/dev/null || true
  fi
  rm -f "$SWITCHBLADE_CONTROL_SOCK"
  rm -rf "$root"
}
trap cleanup EXIT
exec 5<"$root/ready"
IFS= read -r -t 30 ready <&5
jq -e '.ready and .demo and .headless' <<<"$ready"
ctl() { "$bin" ctl --socket "$SWITCHBLADE_CONTROL_SOCK" "$@"; }

shot() {
  ctl screenshot "$out/$1.png" | jq -e '.ok and (.data.warnings == [])'
  test -s "$out/$1.png"
}
search() {
  ctl open "switchblade://search?q=$1" | jq -e '.ok and .data.visible'
  ctl inspect | jq -e --argjson titles "$2" '[.data.elements[] | select(.role == "row") | .label] == $titles'
}
ctl search 'zqxv blorp' | jq -e '[.data[].key] == ["dict:zqxv blorp","cmd:search_files","ql:g"]'
ctl open 'switchblade://search?q=zqxv%20blorp' | jq -e '.ok and .data.visible'
shot fallbacks
ctl run 'zqxv blorp' | jq -e '.ok and .data.kind == "dictionary"'
ctl inspect | jq -e '.data.mode == "dictionary" and .data.query == "zqxv blorp"'
shot dictionary
search 'files%20type%3Adocument' '["README.md","roadmap.md"]'
shot documents
search 'files%20type%3Adocument%20road' '["roadmap.md"]'
shot filtered
ctl search ca | jq -e '.data[0].title == "Calendar"'
ctl run calc | jq -e '.data.ran == "Calculator"'
for q in c ca; do
  ctl open "switchblade://search?q=$q" | jq -e '.ok and .data.visible'
  ctl inspect | jq -e 'any(.data.elements[]; .label == "Calculator" and (.offscreen | not))'
  shot "learned-$q"
done
ctl search ca | jq -e '.data[0].title == "Calculator"'
ctl quit | jq -e '.data.quitting'
wait "$daemon"
daemon=''
"$bin" --demo --headless-mode settings --settings-tab search --settings-page fallbacks \
  --fallbacks cmd:dictionary,cmd:search_files,g --headless-render "$out/choices.png"
test -s "$out/choices.png"
