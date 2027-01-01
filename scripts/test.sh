#!/usr/bin/env bash
# test.sh                   the whole suite; a green run leaves a record (scripts/test-proof.sh)
# test.sh FILE...           these files
# test.sh --changed [BASE]  the tests that what changed since BASE can reach (scripts/test-changed.sh; --changed --list names them)
# test.sh --proved [FILE]   does this tree have a green whole run? FILE: take in the record of another Mac
# test.sh --files           the files of the whole suite
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
case "${1:-}" in
  --changed) shift; exec "$ROOT/scripts/test-changed.sh" "$@" ;;
  --proved) shift; exec "$ROOT/scripts/test-proof.sh" check "$@" ;;
esac

# Every test file the workspace owns: the app's and the shared ui toolkit's.
app_tests() { find src -name '*_tests.blood' -type f | sort; }
shared_tests() { printf '%s\n' libs/ui{,_*}/*_tests.blood libs/plugin{,-*}/*_tests.blood libs/recipe/*_tests.blood; }
if [ "${1:-}" = --files ]; then app_tests; shared_tests; exit; fi

. "$ROOT/scripts/toolchain.sh"
if [ ! -x "$BLOOD" ]; then
  echo "test.sh: missing compiler ($BLOOD). Run ./scripts/bootstrap.sh first." >&2
  exit 1
fi
ensure_std_store
if [ "$(uname -s)" = "Darwin" ]; then
  export MACOSX_DEPLOYMENT_TARGET="${MACOSX_DEPLOYMENT_TARGET:-15.0}"
  bash "$ROOT/scripts/build-translate-mac.sh"
  # Tests save without emptying the cache of the drive (tests/quick_sync_mac.c says why).
  if [ -z "${TEST_FULL_SYNC:-}" ]; then
    mkdir -p "$ROOT/.build"
    quick="$ROOT/.build/quick-sync-$(shasum -a 256 "$ROOT/tests/quick_sync_mac.c" | cut -c1-16).dylib"
    if [ ! -f "$quick" ]; then
      xcrun clang -O2 -Wall -Wextra -Werror -dynamiclib "$ROOT/tests/quick_sync_mac.c" -o "$quick.$$"
      mv -f "$quick.$$" "$quick"
    fi
  fi
fi
DB="${BLOOD_DB:-$ROOT/.blood/store}"
run_tests() {
  if [ -n "${quick:-}" ]; then DYLD_INSERT_LIBRARIES="$quick" run_blood --db "$DB" --format=tty test "$@"
  else run_blood --db "$DB" --format=tty test "$@"; fi
}

START_MS="$(($(date +%s) * 1000))"
log_run() {
  local rc="$1"
  local end_ms elapsed kind
  end_ms="$(($(date +%s) * 1000))"
  elapsed=$((end_ms - START_MS))
  if [ "$rc" -ne 0 ]; then
    kind="refusal"
  elif [ "$elapsed" -ge 5000 ]; then
    kind="slow"
  else
    kind="run"
  fi
  "$ROOT/scripts/blood-feedback.sh" log "$kind" "$elapsed" "test.sh (exit=$rc)" >/dev/null 2>&1 || true
}
trap 'rc=$?; log_run "$rc"' EXIT
if [ "$#" -gt 0 ]; then
  run_tests "$@"
else
  # A record is for the whole suite on one system, so a part leaves none.
  key= log=
  if [ -z "${TEST_SHARD:-}" ]; then
    started="$(date -u +%Y-%m-%dT%H:%M:%SZ)"
    key="$("$ROOT/scripts/test-proof.sh" key)"
    log="$(mktemp "${TMPDIR:-/tmp}/sb-suite.XXXXXX")"
  fi
  # Windows runs the C fixtures from test-win-host.sh. Of a suite in parts, the first runs them.
  case "$(uname -s):${TEST_SHARD:-1/1}" in Darwin:1/*|Linux:1/*|Darwin:libs|Linux:libs) "$ROOT/scripts/test-native.sh" ;; esac
  # TEST_SHARD=2/4 runs the second quarter: every fourth file, so each part gets a like mix.
  # TEST_SHARD=libs runs only the shared packages, which need no compiled app; src:2/4 a quarter of the app's own.
  shard="${TEST_SHARD:-}"
  TESTS=()
  if [ "$shard" != libs ]; then
    while IFS= read -r f; do
      TESTS+=("$f")
    done < <(app_tests)
  fi
  case "$shard" in src:*) shard="${shard#src:}" ;; *) while IFS= read -r f; do TESTS+=("$f"); done < <(shared_tests) ;; esac
  if [ -n "$shard" ] && [ "$shard" != libs ]; then
    part="${shard%/*}" parts="${shard#*/}"
    case "$part$parts" in *[!0-9]*|"") echo "test.sh: TEST_SHARD must look like 2/4, src:2/4 or libs" >&2; exit 2 ;; esac
    if [ "$part" -lt 1 ] || [ "$part" -gt "$parts" ]; then echo "test.sh: TEST_SHARD must look like 2/4, src:2/4 or libs" >&2; exit 2; fi
    PICKED=()
    for ((i = part - 1; i < ${#TESTS[@]}; i += parts)); do PICKED+=("${TESTS[i]}"); done
    TESTS=("${PICKED[@]}")
    echo "test.sh: part $part of $parts, ${#TESTS[@]} files"
  fi
  if [ -z "$key" ]; then
    run_tests "${TESTS[@]}"
  else
    rc=0
    run_tests "${TESTS[@]}" 2>&1 | tee "$log" || rc=$?
    # The run is green whether or not its record could be kept: the reason is said, and --proved says no.
    if [ "$rc" -eq 0 ]; then "$ROOT/scripts/test-proof.sh" write "$key" "$log" "$started" || true; fi
    rm -f "$log"
    exit "$rc"
  fi
fi
