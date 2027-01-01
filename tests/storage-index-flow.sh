#!/usr/bin/env bash
# Headless only: shared allocation is visible, and a demo must never index HOME.
set -euo pipefail
bin=${1:-.build/switchblade}
out=${2:-.build/proof/storage-engine}
. "$(dirname "$0")/headless-look.sh"
mkdir -p "$out"
root=$(mktemp -d "${PI_SCRATCH:-${TMPDIR:-/tmp}}/ks-storage.XXXXXXXX")
export HOME="$root" SWITCHBLADE_HOME="$root/profile"
mkdir -p "$SWITCHBLADE_HOME/share"
look '.mode == "storage" and any(.elements[]; .role == "row" and .label == "Library")' --headless-mode storage
"$bin" --demo --headless-mode storage --headless-render "$out/home.png"
test -s "$out/home.png"
test ! -e "$SWITCHBLADE_HOME/share/storage-v1.index"
"$bin" --demo --motion-trace
