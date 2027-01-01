#!/bin/bash
# Optional macOS add-on. No launcher build step or link dependency.
set -eu
cd "$(dirname "$0")"
out=../../.build
mkdir -p "$out/raycast"
node_modules/.bin/esbuild runtime.ts --bundle --platform=browser --target=safari16 \
  --define:process.env.NODE_ENV='"production"' --format=iife --global-name=Worker \
  --footer:js='Worker.run' --outfile="$out/raycast/runtime.js"
(
  cd "$out/raycast"
  printf '\0' >>runtime.js
  xxd -i runtime.js >runtime.h
)
# Preserve all browser adapter notices next to the optional binary.
for pkg in path-browserify events buffer base64-js ieee754 safe-buffer string_decoder querystring-es3 @noble/hashes; do
  notice="node_modules/$pkg/LICENSE"
  if [[ $pkg == querystring-es3 ]]; then notice="node_modules/$pkg/License.md"; fi
  printf '\n%s\n' "$pkg"
  cat "$notice"
done >"$out/keystack-raycast-NOTICES.txt"
clang -DJS_CPU_SECONDS=30 -O2 -Wall -Wextra -Werror -I"$out/raycast" worker.c ../exthost/{wire,sandbox_posix}.c \
  -framework JavaScriptCore -o "$out/keystack-raycast"
