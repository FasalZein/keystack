#!/bin/bash
# Download only the pinned dependency closure. Never install or evaluate package scripts.
set -euo pipefail
cd "$(dirname "$0")"
sha=8f7ec57a2d499b462710acc00f82e5ef7e5803dd
url=https://raw.githubusercontent.com/raycast/extensions/$sha
work=$(mktemp -d "${TMPDIR:-/tmp}/ks-samples.XXXXXXXX")
trap 'rm -rf "$work"' EXIT
out=$PWD/../../.build/raycast/samples
mkdir -p "$out"
while read -r hash path; do
  mkdir -p "$work/$(dirname "$path")"
  src=extensions/$path
  if [[ $path == LICENSE ]]; then src=LICENSE; fi
  curl --max-time 20 -fsS "$url/$src" -o "$work/$path"
done <samples.sha256
(cd "$work" && shasum -a 256 -c -) <samples.sha256
printf 'module.exports=api;\n' >"$work/api.cjs"
printf 'module.exports=React;\n' >"$work/react.cjs"
package() {
  local name=$1 entry=$2 preferences=$3
  local target=$out/$name.raycast
  node_modules/.bin/esbuild "$work/$name/src/$entry.tsx" --bundle --platform=browser \
    --target=safari16 --format=cjs --minify --legal-comments=inline \
    --alias:@raycast/api="$work/api.cjs" --alias:@raycast/utils="$work/api.cjs" --alias:react="$work/react.cjs" \
    --outfile="$work/command.js"
  {
    echo "// github.com/raycast/extensions/$sha"
    echo "api.configure({extensionName:'$name',commandName:'$entry',preferences:$preferences});"
    for notice in "$work/LICENSE" "$work/$name/LICENSE"; do
      if [[ -f $notice ]]; then sed 's|^|// |' "$notice"; echo; fi
    done
    cat "$work/command.js"
  } >"$target"
  test "$(wc -c <"$target")" -le 65536
  shasum -a 256 "$target"
}
package nato-phonetic-alphabet full-alphabet '{}'
package strftime-cheatsheet search-format-codes '{defaultAction:"copy"}'
package http-mime index '{}'
package minecraft-color-codes index '{hexUpperCase:true,prefix1:"§",prefix2:"&"}'
package ascii-kit glyphs '{}'
