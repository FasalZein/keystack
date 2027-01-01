#!/bin/bash
# Distinct workflows, built through the public-folder importer, not hand-written adapters.
set -eu
cd "$(dirname "$0")"
revision=8f7ec57a2d499b462710acc00f82e5ef7e5803dd
out=${1:?choose a new output directory}
mkdir -m 700 "$out"
run() {
  node import.ts "$revision" "$1" "$2" "$out/$1" "${@:3}"
}
run dad-jokes index copy https:icanhazdadjoke.com
curl --max-time 12 -fsS -H 'Accept: application/json' https://icanhazdadjoke.com/ -o "$out/joke.json"
run css-calculations clamp_px copy notify
run loan-calculator calculate notify
run http-mime index store copy
run markdown-table-generator generate-markdown-table copy notify
