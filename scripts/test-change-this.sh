#!/usr/bin/env bash
# Offline CLI contract test. Needs the built launcher, jq, tsc and wasm-ld (22+).
set -euo pipefail
export KEYSTACK_SDK=$(cd "$(dirname "$0")/.." && pwd)
ks=${KS_BIN:-$KEYSTACK_SDK/.build/switchblade}
work=$(mktemp -d "${TMPDIR:-/tmp}/change-this.XXXXXX")
trap 'rm -rf "$work"' EXIT
export HOME="$work" SWITCHBLADE_HOME="$work/demo"
cd "$work"
"$ks" ext parts --json >parts.json
jq -er '.[] | select(.allowed | any(. == "add" or . == "replace" or . == "wrap")) | .id' parts.json >ids
failed=0
if (( $# )); then printf '%s\n' "$@" >ids; fi
while read -r id; do
  echo "Testing $id"
  "$ks" ext parts show "$id" --json | jq -e --arg id "$id" '
    .id == $id and .create == ("keystack ext create my-change --part " + $id)
    and ([.shape, .limits, .rights, .docs] | all(length > 0))' >/dev/null
  slug=my-${id//./-}
  if ! "$ks" ext create "$slug" --part "$id" || ! "$ks" ext test "$slug"; then failed=1; fi
done <ids
if (( $# )); then exit "$failed"; fi
for args in 'secure.fields' '../plugins' 'root.footer --template wasm'; do
  if "$ks" ext create refused --part $args; then exit 1; fi
  test ! -e refused
done
if "$ks" ext create my-root-footer --part root.groups; then exit 1; fi
exit "$failed"
