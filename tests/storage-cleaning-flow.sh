#!/usr/bin/env bash
# Denial only. Never prompt or remove anything outside the disposable home.
set -euo pipefail
bin=${1:?path to debug CLI}
work=${PI_SCRATCH:-${TMPDIR:-/tmp}}
home=$(mktemp -d "$work/clean-flow.XXXXXXXX")
trap 'rm -rf "$home"' EXIT
export HOME="$(cd "$home" && pwd -P)"
export SWITCHBLADE_HOME="$HOME/profile"
file="$HOME/Dev/demo/target/debug/deps/libdemo-1234567890abcdef.rlib"
mkdir -p "$(dirname "$file")" "$HOME/.Trash" "$SWITCHBLADE_HOME/share"
printf '[package]\n' > "$HOME/Dev/demo/Cargo.toml"
printf '!<arch>\nlib.rmeta' > "$file"
printf '{"demo":"Manage","reader":"Read"}' > "$SWITCHBLADE_HOME/share/agents.json"
chmod 600 "$SWITCHBLADE_HOME/share/agents.json"
id=$("$bin" storage leftovers --json | jq -er --arg file "$file" 'select(length == 1 and .[0].path == $file and .[0].can_trash and .[0].can_delete_now) | .[0].id')
for client in reader demo; do
  for action in trash delete-final; do
    if "$bin" storage leftovers --json --client "$client" "--confirm-$action" "$id" </dev/null; then
      echo "A client name authorized $action without a person" >&2; exit 1
    fi
    [[ -f "$file" && ! -e "$HOME/.keystack-storage-history.jsonl" ]]
  done
done
if "$bin" storage leftovers --json --confirm-trash "$id" </dev/null; then exit 1; fi
# A request, unlike the obsolete confirmation flags, can be made without
# a running app. It must only list the selected files, never create history.
if "$bin" storage leftovers --json --client reader --review-trash "$id"; then exit 1; fi
if "$bin" storage leftovers --json --review-trash "$id" "$id"; then exit 1; fi
for client in terminal demo; do
  args=()
  if [[ $client = demo ]]; then args=(--client demo); fi
  "$bin" storage leftovers --json ${args[@]+"${args[@]}"} --review-trash "$id" 2>"$home/message" |
    jq -e --arg id "$id" 'length == 1 and .[0].id == $id'
  grep -q 'Listing only' "$home/message"
  [[ -f "$file" && ! -e "$HOME/.keystack-storage-history.jsonl" ]]
done
mkdir -p "$HOME/Applications/Demo.app/Contents" "$HOME/Library/Caches/org.example.ksdemo" "$HOME/Library/Logs/org.example.ksdemo-extra"
printf '%s' '<plist version="1.0"><dict><key>CFBundleIdentifier</key><string>org.example.ksdemo</string></dict></plist>' > "$HOME/Applications/Demo.app/Contents/Info.plist"
"$bin" storage apps --json | jq -e --arg cache "$HOME/Library/Caches/org.example.ksdemo" 'length == 1 and .[0].bundle_id == "org.example.ksdemo" and .[0].related == [$cache] and (.[0].can_trash | not)'
# A foreground pseudo-terminal is still not evidence of a human decision.
/usr/bin/script -q /dev/null "$bin" storage leftovers --json --client demo --confirm-trash "$id" </dev/null > "$home/transcript" || :
grep -q 'open Keystack' "$home/transcript"
[[ -f "$file" && ! -e "$HOME/.keystack-storage-history.jsonl" ]]
if "$bin" storage history --json --client demo --confirm-undo Keystack-00000000-0000-0000-0000-000000000000 </dev/null; then exit 1; fi
"$bin" storage history --json | jq -e 'length == 0'
echo 'clean: dry run works; neither a Read nor a Manage name authorizes offline changes'
