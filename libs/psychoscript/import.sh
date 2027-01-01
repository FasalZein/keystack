#!/usr/bin/env bash
# Run with local clones of anomalyco/psychoscript and anomalyco/blood.
set -euo pipefail
ps=$(cd "${1:?psychoscript checkout}" && pwd)
blood=$(cd "${2:?blood checkout}" && pwd)
cd "$(dirname "$0")"
rev=aebf7d674d4c1467d543d125d1b00e3827797ac8
[[ $(git -C "$blood" rev-parse 'v0.0.26^{commit}') == 5e39bf1df33b6f948a10ad29dc8060682bf0233d ]]
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
mkdir "$tmp/core"
git -C "$ps" archive "$rev:blood/psychoscript" package.blood src | tar -x -C "$tmp/core"
git -C "$ps" show "$rev:LICENSE" > "$tmp/core/LICENSE"
git -C "$blood" archive v0.0.26:pkg regex | tar -x -C "$tmp"
git -C "$blood" show v0.0.26:LICENSE > "$tmp/regex/LICENSE"
git -C "$blood" show v0.0.26:UNICODE-LICENSE.txt > "$tmp/regex/UNICODE-LICENSE.txt"
for dir in core regex; do
    [[ ! -e $dir ]] || diff -qr "$dir" "$tmp/$dir" || { echo "Move existing $dir aside before updating" >&2; exit 1; }
    [[ -e $dir ]] || mv "$tmp/$dir" .
done
