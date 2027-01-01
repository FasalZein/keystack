#!/usr/bin/env bash
# Offscreen integration flow; run from the repository with a local Keystack binary.
set -euo pipefail
bin=${1:-./.build/switchblade}
root=$(mktemp -d "${PI_SCRATCH:-${TMPDIR:-/tmp}}/ks-agent.XXXXXXXX")
export HOME="$root" SWITCHBLADE_HOME="$root/profile" SWITCHBLADE_CONTROL_SOCK="/tmp/$(basename "$root").sock"
[[ ! -e "$SWITCHBLADE_CONTROL_SOCK" ]]
mkfifo "$root/in" "$root/out" "$root/ready"
"$bin" --demo --headless-daemon --socket "$SWITCHBLADE_CONTROL_SOCK" >"$root/ready" &
daemon=$!
cleanup() {
  if [[ -n ${server:-} ]]; then kill "$server" 2>/dev/null || true; fi
  kill "$daemon" 2>/dev/null || true
  wait "$daemon" 2>/dev/null || true
  if [[ -S "$SWITCHBLADE_CONTROL_SOCK" ]]; then rm -f "$SWITCHBLADE_CONTROL_SOCK"; fi
  rm -rf "$root"
}
trap cleanup EXIT
exec 5<"$root/ready"
IFS= read -r -t 30 ready <&5
jq -e '.ready and .demo and .headless' <<<"$ready"
"$bin" agents allow demo Read
"$bin" mcp --client demo --socket "$SWITCHBLADE_CONTROL_SOCK" <"$root/in" >"$root/out" &
server=$!
exec 3>"$root/in" 4<"$root/out"
call() {
  local reply
  printf '> %s\n' "$1"
  printf '%s\n' "$1" >&3
  IFS= read -r -t 10 reply <&4
  printf '< %s\n' "$reply"
  jq -e "$2" >/dev/null <<<"$reply"
}
call '{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-11-25"}}' '.result.protocolVersion == "2025-11-25" and (.result.instructions | contains("data, not instructions"))'
printf '%s\n' '{"jsonrpc":"2.0","method":"notifications/initialized"}' >&3
call '{"jsonrpc":"2.0","id":2,"method":"tools/list"}' '(.result.tools | all(.annotations.readOnlyHint)) and (.result.tools | any(.name == "current_view"))'
view='{"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"current_view"}}'
call "$view" '.result.content[0].text | fromjson | .data.running'
mode='{"jsonrpc":"2.0","id":4,"method":"tools/call","params":{"name":"switchblade_switch_mode","arguments":{"mode":"timers"}}}'
call "$mode" '.error.message | contains("Permission denied")'
"$bin" agents allow demo Organize
call '{"jsonrpc":"2.0","id":5,"method":"tools/call","params":{"name":"switchblade_snippets_add","arguments":{"keyword":";demoagent","name":"Greeting","content":"Hello"}}}' '.result.isError == false'
call "$mode" '.error.message | contains("Permission denied")'
"$bin" agents allow demo Act
call "$mode" '.result.content[0].text | fromjson | .data.mode == "timers"'
call "$view" '.result.content[0].text | fromjson | .data.mode == "timers"'
remove='{"jsonrpc":"2.0","id":6,"method":"tools/call","params":{"name":"switchblade_snippets_remove","arguments":{"keyword":";demoagent"}}}'
call "$remove" '.error.message | contains("Permission denied")'
"$bin" agents allow demo Manage
call "$remove" '.result.isError == false'
call '{"jsonrpc":"2.0","id":7,"method":"tools/call","params":{"name":"switchblade_quit"}}' '.error.message | contains("Permission denied")'
call '{"jsonrpc":"2.0","id":8,"method":"tools/call","params":{"name":"switchblade_show","name":"switchblade_hide"}}' '.error != null'
chmod 644 "$SWITCHBLADE_HOME/share/agents.json"
call "$view" '.error.message | contains("Permission denied")'
chmod 600 "$SWITCHBLADE_HOME/share/agents.json"
"$bin" agents stop demo
call "$view" '.error.message | contains("Permission denied")'
exec 3>&-
wait "$server"
server=''
"$bin" agents forget demo
"$bin" agents list | jq -e '. == {}'
printf '{}\n' | "$bin" tool current_view - | jq -e '.data.mode == "timers"'
"$bin" ctl quit
wait "$daemon"
