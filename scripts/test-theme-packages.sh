#!/usr/bin/env bash
# Exercise only demo data. The offscreen window and launcher must agree on the chosen appearance.
set -euo pipefail
cd "$(dirname "$0")/.."
bin="${KEYSTACK_BIN:-.build/switchblade}"
out="${1:?pass an output directory}"
mkdir -p "$out"
profile="$(mktemp -d "${PI_SCRATCH:-${TMPDIR:-/tmp}}/ks-theme.XXXXXX")"
trap 'rm -rf "$profile"' EXIT
export HOME="$profile" SWITCHBLADE_HOME="$profile/store"
for slug in keystack ultraviolet estuary; do
  set -- --demo
  if [[ $slug != keystack ]]; then
    "$bin" ext test "plugins/$slug" --json
    set -- "$@" --demo-theme "plugins/$slug/switchblade.toml"
  fi
  for mode in light dark; do
    stem="$out/$slug-$mode"
    "$bin" "$@" "--$mode" --headless-render "$stem-root.png"
    "$bin" "$@" "--$mode" --headless-mode clipboard --headless-render "$stem-list.png"
    "$bin" "$@" "--$mode" --headless-mode ai-demo --headless-render "$stem-ai.png"
    "$bin" "$@" "--$mode" --headless-actions --headless-render "$stem-actions.png"
    "$bin" "$@" "--$mode" --headless-mode ai-permission --headless-render "$stem-permission.png"
    "$bin" window "$@" "--$mode" --section appearance --render "$stem-settings.png"
  done
done
# Ultraviolet has no matching light appearance; a paired package must change both.
for view in root list ai actions permission; do
  cmp "$out/keystack-light-$view.png" "$out/ultraviolet-light-$view.png"
  for mode in light dark; do
    if cmp -s "$out/keystack-$mode-$view.png" "$out/estuary-$mode-$view.png"; then
      echo "Estuary did not change $view in $mode" >&2
      exit 1
    fi
  done
done
