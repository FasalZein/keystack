#!/usr/bin/env bash
# Build a Switchblade WebAssembly plugin in an isolated staged workspace.
#   scripts/build-plugin.sh <plugin-dir> [-o <output.wasm>] [--dev]
set -eu
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
CALLER_PWD="$(pwd)"
# shellcheck source=scripts/toolchain.sh
. "$ROOT/scripts/toolchain.sh"
if [ ! -x "$BLOOD" ]; then
  echo "build-plugin.sh: missing compiler ($BLOOD). Run ./scripts/bootstrap.sh first." >&2
  exit 1
fi
ensure_std_store || { echo "build-plugin.sh: stdlib setup failed." >&2; exit 1; }

# Blood 0.0.30 emits LLVM 23 bitcode. LLD 21 can link some guests but
# rejects newer attributes; 22 is the oldest known compatible reader.
select_wasm_ld() {
  local candidate version
  local candidates=() seen=""
  if [[ -n "${BLOOD_WASM_LD:-}" ]]; then
    candidates=("$BLOOD_WASM_LD")
  else
    candidates=(wasm-ld wasm-ld-23 wasm-ld-22
      /{opt/homebrew,usr/local}/opt/{lld,lld@23,lld@22,llvm,llvm@23,llvm@22}/bin/wasm-ld
      /usr/lib/llvm-{23,22}/bin/wasm-ld /usr/local/llvm/bin/wasm-ld
      "${BLOOD_LLVM_BIN:-/usr/bin}/wasm-ld" "${ProgramFiles:-/c/Program Files}/LLVM/bin/wasm-ld.exe"
      "/c/Program Files/LLVM/bin/wasm-ld.exe")
  fi
  for candidate in "${candidates[@]}"; do
    if command -v cygpath >/dev/null 2>&1 && [[ "$candidate" == *:* ]]; then
      candidate="$(cygpath -u "$candidate")" || continue
    fi
    candidate="$(command -v "$candidate")" || continue
    if [[ "$candidate" != /* ]]; then candidate="$CALLER_PWD/$candidate"; fi
    if [[ "$seen" == *"|$candidate|"* ]]; then continue; fi
    seen+="|$candidate|"
    version="$("$candidate" --version 2>/dev/null)" || continue
    if [[ "$version" =~ LLD[[:space:]]+([0-9]+) && ${BASH_REMATCH[1]} -ge 22 ]]; then
      export BLOOD_WASM_LD="$candidate"
      return 0
    fi
  done
  echo "build-plugin.sh: cannot find a compatible wasm-ld for Blood's LLVM 23 bitcode${BLOOD_WASM_LD:+ at $BLOOD_WASM_LD} (need LLD 22+)." >&2
  echo 'Install lld@22 (brew), lld-22 (Linux) or LLVM (Windows), then set BLOOD_WASM_LD to its wasm-ld executable.' >&2
  return 1
}
case "${1:-}" in
  ''|-h|--help) ;;
  *) select_wasm_ld ;;
esac
exec env SB_ROOT="$ROOT" SB_BLOOD="$BLOOD" "$BLOOD" run "$ROOT/tools/build_plugin.blood" -- "$@"
