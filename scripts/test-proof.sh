#!/usr/bin/env bash
# The record of a green run of the whole suite: which tree, which compiler, which system, how many tests.
#   test-proof.sh key           the number of this tree: a hash over every file a test can see (pages no test reads are left out)
#   test-proof.sh check [FILE]  does this tree have a green whole run? FILE: a record another Mac made; a good one is kept here
#   test-proof.sh commits       the commits that have one, newest first
#   test-proof.sh write KEY LOG STARTED   called by test.sh after a green whole run
# A record holds the whole output of its run, and the check counts the tests in it again. That shows a record that was cut,
# edited or taken from another tree. It is no signature: who wants to forge 6000 lines can.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
. "$ROOT/scripts/toolchain.sh"
. "$ROOT/scripts/lib/test-files.sh"

sha() { if command -v sha256sum >/dev/null 2>&1; then sha256sum "$@"; else shasum -a 256 "$@"; fi; }

# Git's own folder is shared by all worktrees of the repository, so a run in one counts in the others.
proofs() {
  if [ -n "${SWITCHBLADE_PROOFS:-}" ]; then echo "$SWITCHBLADE_PROOFS"
  elif at_git_top; then echo "$(cd "$(git rev-parse --git-common-dir)" && pwd)/test-proofs"
  else echo "$ROOT/.blood/test-proofs"; fi
}

key() {
  local f list
  list="$(mktemp "${TMPDIR:-/tmp}/sb-proof.XXXXXX")"
  test_pages_load
  while IFS= read -r -d '' f; do
    [ -f "$f" ] || continue
    case "$f" in *.md|docs/*|changelog/*|.agents/*) if page_is_free "$f"; then continue; fi ;; esac
    printf '%s\0' "$f"
    # A script that lost its right to run is another tree.
    if [ -x "$f" ]; then printf 'x %s\n' "$f" >> "$list.x"; fi
  done < <(tree_files) > "$list"
  { xargs -0 "$(command -v sha256sum || command -v shasum)" $(command -v sha256sum >/dev/null || echo -a 256) < "$list"; cat "$list.x"; } |
    LC_ALL=C sort | sha | cut -c1-64
  rm -f "$list" "$list.x"
}

compiler() { { sha < "$BLOOD"; sha < "$BLOOD_STD_STORE/sysroot.k2"; } | sha | cut -c1-64; }
system() { echo "$(uname -s) $(uname -m)"; }
version() { if [ "$(uname -s)" = Darwin ]; then echo "macOS $(sw_vers -productVersion), SDK $(xcrun --sdk macosx --show-sdk-version 2>/dev/null || echo none)"; else uname -r; fi; }
field() { sed -n "1,/^\$/s/^$1: //p" "$2" | head -1; }
# The number of one word in the last line of the compiler: passed=6401.
count() { grep -aE '^(ok )?listed=' "$2" | tail -1 | grep -oE "$1=[0-9]+" | cut -d= -f2; }

green() { # LOG: every test picked ran green, and as many green lines stand in the log as the last line says
  local picked passed skipped
  picked="$(count picked "$1" || true)" passed="$(count passed "$1" || true)" skipped="$(count skipped "$1" || true)"
  grep -aqE '^ok listed=0 .* failed=0 .* refused=0( |$)' "$1" || { echo "its last line is not green"; return 1; }
  [ "${passed:-0}" -gt 0 ] && [ "$picked" = "$((passed + ${skipped:-0}))" ] || { echo "not every test passed"; return 1; }
  [ "$(grep -acE '^  pass( |$)' "$1")" = "$passed" ] || { echo "the log does not show $passed green tests"; return 1; }
}

judge() { # FILE KEY TMP: why this record does not prove this tree, or nothing
  gunzip -c "$1" > "$3/all" 2>/dev/null || { echo "the record is damaged"; return 1; }
  sed '1,/^$/d' "$3/all" > "$3/log"
  sed '/^$/q' "$3/all" | grep -v '^seal: ' > "$3/head"
  [ "$(field seal "$3/all")" = "$(sha < "$3/head" | cut -c1-64)" ] || { echo "the record was edited"; return 1; }
  [ "$(field log "$3/all")" = "$(sha < "$3/log" | cut -c1-64)" ] || { echo "the log in the record was edited"; return 1; }
  [ "$(field tree "$3/all")" = "$2" ] || { echo "the record is of another tree"; return 1; }
  [ "$(field system "$3/all")" = "$(system)" ] || { echo "the record is of another system ($(field system "$3/all"))"; return 1; }
  [ "$(field compiler "$3/all")" = "$(compiler)" ] || { echo "the record is of another compiler"; return 1; }
  [ "$(field passed "$3/all")" = "$(count passed "$3/log")" ] || { echo "the number of tests was edited"; return 1; }
  green "$3/log"
}

verb="${1:-check}"; [ "$#" -eq 0 ] || shift
case "$verb" in
  key) key ;;
  commits) # commits with a record of a tree without loose changes, newest first
    for f in $(ls -t "$(proofs)"/*-"$(uname -s)-$(uname -m)".gz 2>/dev/null); do
      gunzip -c "$f" | sed -n '1,/^$/s/^commit: \([0-9a-f]*\)$/\1/p'
    done ;;
  write)
    ensure_std_store
    k="$1" log="$2" started="$3"
    why="$(green "$log")" || { echo "test.sh: no record of this run: $why" >&2; exit 1; }
    [ "$(key)" = "$k" ] || { echo "test.sh: no record of this run: a file changed while it ran" >&2; exit 1; }
    dir="$(proofs)"; mkdir -p "$dir"
    tmp="$(mktemp -d "$dir/.new.XXXXXX")"; trap 'rm -rf "$tmp"' EXIT
    {
      echo "A green run of the whole test suite"
      echo "tree: $k"
      echo "commit: $(git rev-parse HEAD 2>/dev/null || echo unknown)$([ -z "$(git status --porcelain 2>/dev/null)" ] || echo ' and changes')"
      echo "compiler: $(compiler)"
      echo "system: $(system)"
      echo "version: $(version)"
      echo "started: $started"
      echo "ended: $(date -u +%Y-%m-%dT%H:%M:%SZ)"
      echo "passed: $(count passed "$log")"
      echo "log: $(sha < "$log" | cut -c1-64)"
    } > "$tmp/head"
    # The seal covers the empty line too, as the check reads it.
    echo >> "$tmp/head"
    { sed '$d' "$tmp/head"; echo "seal: $(sha < "$tmp/head" | cut -c1-64)"; echo; cat "$log"; } | gzip -9 > "$tmp/one"
    mv -f "$tmp/one" "$dir/$k-$(uname -s)-$(uname -m).gz"
    # Ten are plenty: an older tree can be tested again.
    ls -t "$dir"/*.gz | tail -n +11 | while IFS= read -r old; do rm -f "$old"; done
    echo "test.sh: green run kept as $dir/$k-$(uname -s)-$(uname -m).gz"
    ;;
  check)
    ensure_std_store
    k="$(key)"; dir="$(proofs)"; file="${1:-$dir/$k-$(uname -s)-$(uname -m).gz}"
    if [ ! -f "$file" ]; then
      echo "NOT PROVED: no green run of the whole suite for this tree ($k). ./scripts/test.sh makes one." >&2; exit 1
    fi
    tmp="$(mktemp -d "${TMPDIR:-/tmp}/sb-proof.XXXXXX")"; trap 'rm -rf "$tmp"' EXIT
    why="$(judge "$file" "$k" "$tmp")" || { echo "NOT PROVED: $why ($file). ./scripts/test.sh makes a new one." >&2; exit 1; }
    if [ "$#" -gt 0 ]; then mkdir -p "$dir"; cp "$file" "$dir/.in.$$"; mv -f "$dir/.in.$$" "$dir/$k-$(uname -s)-$(uname -m).gz"; fi
    echo "PROVED: $(field passed "$tmp/all") tests green on $(field commit "$tmp/all"), $(field version "$tmp/all"), $(field ended "$tmp/all"); tree $k"
    ;;
  *) echo "test-proof.sh: key, check [FILE] or write KEY LOG STARTED" >&2; exit 2 ;;
esac
