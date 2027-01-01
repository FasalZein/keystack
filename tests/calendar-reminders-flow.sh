#!/usr/bin/env bash
# Exercise the demo only. A fresh, private profile cannot reach system calendars.
set -euo pipefail
bin=${1:-./.build/switchblade}
out=${2:-.build/proof/calendar-reminders}
. "$(dirname "$0")/headless-look.sh"
mkdir -p "$out"
root=$(mktemp -d "${PI_SCRATCH:-${TMPDIR:-/tmp}}/ks-agenda.XXXXXXXX")
export HOME="$root" SWITCHBLADE_HOME="$root/profile"
# shot NAME JQ_FILTER ARG...: the screen must hold what JQ_FILTER says before its picture counts.
shot() {
  name=$1; filter=$2; shift 2
  look "$filter" "$@"
  "$bin" --demo --headless-render "$out/$name.png" "$@"
  test -s "$out/$name.png"
}
shot root '.mode == "root"' --widgets schedule
shot alarm 'any(.elements[]; .role == "row" and (.label + .subtitle | contains("pay rent")))' --headless-query 'remind me tomorrow at 9am to pay rent'
for q in calendars 'busy 1' meetings 'meetings 5' 'join with Safari' 'auto join' 'free tomorrow' 'free friday'; do
  shot "${q// /-}" ".mode == \"schedule\" and .query == \"$q\"" --headless-mode schedule --headless-query "$q"
done
shot armed '.mode == "schedule"' --headless-mode schedule --headless-card meeting-armed
shot reminders '.mode == "timers" and .query == "reminders"' --headless-mode timers --headless-card apple-list
shot review '.query == "reminders add 2 pay rent friday 9am"' --headless-mode timers --headless-card apple-review
shot saved '.mode == "timers" and .query == "reminders"' --headless-mode timers --headless-card apple-save
