#!/usr/bin/env bash
# Partial local snapshots through the real TSV readers in the offscreen demo.
set -euo pipefail
bin=${1:-./.build/switchblade}
out=${2:-.build/proof/linux-calendar}
. "$(dirname "$0")/headless-look.sh"
mkdir -p "$out"
root=$(mktemp -d "${PI_SCRATCH:-${TMPDIR:-/tmp}}/ks-agenda.XXXXXXXX")
export HOME="$root" SWITCHBLADE_HOME="$root/profile"
# shot NAME JQ_FILTER MODE ARG...: the screen must hold what JQ_FILTER says before its picture counts.
shot() {
  name=$1; filter=$2; shift 2
  look "$filter" --headless-mode "$@"
  "$bin" --demo --headless-render "$out/$name.png" --headless-mode "$@"
  test -s "$out/$name.png"
}
shot schedule 'any(.elements[]; .label == "Team sync")' schedule --headless-card partial-import
shot empty '.mode == "schedule" and all(.elements[]; .label != "Team sync")' schedule --headless-card partial-import-empty
shot free '.mode == "schedule" and .query == "free tomorrow"' schedule --headless-card partial-import --headless-query 'free tomorrow'
shot contacts 'any(.elements[]; .label == "Alex Example")' contacts --headless-card partial-import
