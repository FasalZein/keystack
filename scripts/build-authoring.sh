#!/usr/bin/env bash
# Stage only author-facing files. No build scripts or compiler in the app.
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
base=${1:?resource directory}/authoring
mkdir -p "$base/src/exthost" "$base/docs" "$base/assets/icons"
cp -f "$ROOT/src/exthost/keystack.d.ts" "$ROOT/src/exthost/README.md" "$base/src/exthost/"
cp -f "$ROOT"/src/distribution/catalog.json "$base/"
cp -f "$ROOT"/docs/*.md "$base/docs/"
cp -f "$ROOT"/assets/icons/*.svg "$base/assets/icons/"
for manifest in "$ROOT"/plugins/*/switchblade.toml; do
  folder=$(dirname "$manifest")
  example="$base/plugins/$(basename "$folder")"
  mkdir -p "$example"
  cp -f "$manifest" "$example/"
  for file in main.ts recipe.txt fixtures.json; do
    if [[ -f "$folder/$file" ]]; then cp -f "$folder/$file" "$example/"; fi
  done
done
