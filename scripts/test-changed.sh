#!/usr/bin/env bash
# Runs only the tests a change can reach: ./scripts/test.sh --changed [BASE]; with --list it only names them.
# BASE is the commit that was green. Without it: the newest commit with a green whole run (test-proof.sh) behind this one.
# The compiler follows calls, types and layers from every changed source file to the tests. What it cannot follow runs
# everything: C, scripts, resources, package files, a file that is gone. A test that reads sources as text always runs.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
. "$ROOT/scripts/toolchain.sh"
. "$ROOT/scripts/lib/test-files.sh"
ensure_std_store
DB="${BLOOD_DB:-$ROOT/.blood/store}"

only_list=
if [ "${1:-}" = --list ]; then only_list=1; shift; fi
base="${1:-}"
if [ -z "$base" ]; then
  for c in $("$ROOT/scripts/test-proof.sh" commits); do
    if git merge-base --is-ancestor "$c" HEAD 2>/dev/null; then base="$c"; break; fi
  done
  [ -n "$base" ] || { echo "test.sh: no green whole run behind this commit: name the commit that was green (--changed BASE)" >&2; exit 2; }
fi
git rev-parse --verify --quiet "$base^{commit}" >/dev/null || { echo "test.sh: no such commit: $base" >&2; exit 2; }

whole() {
  echo "test.sh: everything runs: $1"
  [ -z "$only_list" ] || exit 0
  exec "$ROOT/scripts/test.sh"
}

# What the compiler is asked about for one changed source: the functions whose inside changed, or the whole file when a line
# at the left edge changed (a name, a signature, an attribute, a constant, a new function) or a line outside a function.
asked() {
  local diff
  diff="$(git diff -U0 --no-color --no-ext-diff "$base" -- "$1")"
  if [ -z "$diff" ] || grep -qE '^[+-][^[:space:]+-]|^[+-][+-]' <<< "$(sed '1,/^+++ /d' <<< "$diff")"; then echo "$1"; return; fi
  awk -v file="$1" '
    NR == FNR {
      if (/^@@ /) {
        split($3, at, ","); first = substr(at[1], 2) + 0; n = at[2] == "" ? 1 : at[2] + 0
        if (n == 0) { want[first]; want[first + 1] }
        for (i = 0; i < n; i++) want[first + i]
      }
      next
    }
    /^namespace / { space = $2 }
    /^[^ \t})]/ { fn = ""; if (match($0, /^(pub |priv )?fn [A-Za-z0-9_.]+/)) { fn = substr($0, 1, RLENGTH); sub(/.* /, "", fn) } }
    FNR in want { seen++; if (fn == "" || space == "") whole = 1; else names[space "." fn] }
    /^}/ { fn = "" }
    END { for (l in want) lines++; if (whole || seen < lines) print file; else for (x in names) print x }
  ' <(printf '%s\n' "$diff") "$1"
}

test_pages_load
sources=() tests=() count=0
while IFS= read -r -d '' f; do
  count=$((count + 1))
  if page_is_free "$f"; then continue; fi
  case "$f" in
    *[!A-Za-z0-9_./-]*) whole "$f has a name the compiler may read as something else" ;;
    */package.blood) whole "$f says what is built" ;;
    src/*_tests.blood|libs/*_tests.blood) [ -f "$f" ] || whole "$f is gone"; tests+=("$f") ;;
    src/*.blood|libs/*.blood) [ -f "$f" ] || whole "$f is gone"; sources+=("$f") ;;
    *) whole "$f is no Blood source" ;;
  esac
done < <({ git diff --name-only --no-renames -z "$base" --; git ls-files -z --others --exclude-standard; } | tr '\0' '\n' | grep -v '^\.toolchain$' | sort -u | tr '\n' '\0')

if [ $((${#sources[@]} + ${#tests[@]})) -eq 0 ]; then
  echo "test.sh: $count files changed since $base, none that a test can see"
  exit 0
fi

suite="$(mktemp "${TMPDIR:-/tmp}/sb-changed.XXXXXX")"
trap 'rm -rf "$suite" "$suite".*' EXIT
"$ROOT/scripts/test.sh" --files > "$suite"

# A test file lends helpers to others: a file that names something declared in a changed one runs too, and so on.
: > "$suite.in"
[ ${#tests[@]} -eq 0 ] || printf '%s\n' "${tests[@]}" | sort -u > "$suite.in"
cp "$suite.in" "$suite.new"
while [ -s "$suite.new" ]; do
  tr '\n' '\0' < "$suite.new" | xargs -0 sed -nE 's/^(pub |priv )?(extern )?(fn|const|struct|enum|layer|trait|type|service|effect) +([A-Za-z_][A-Za-z0-9_]*).*/\4/p' | sort -u > "$suite.names"
  [ -s "$suite.names" ] || break
  tr '\n' '\0' < "$suite" | xargs -0 grep -lwFf "$suite.names" | sort -u | comm -13 "$suite.in" - > "$suite.new" || true
  sort -u "$suite.in" "$suite.new" -o "$suite.in"
done

# Tests that read sources as text: no call leads to them. One that names a changed file or a folder above it runs, also when
# the name goes on with a variable, and so does one that hands the root of the repository on.
if [ $((${#sources[@]} + ${#tests[@]})) -gt 0 ]; then
  printf '%s\n' ${sources[@]+"${sources[@]}"} ${tests[@]+"${tests[@]}"} > "$suite.moved"
  tr '\n' '\0' < "$suite" | xargs -0 grep -HoE '"(\./)?(src|libs)(/[^"]*)?"|Fs\.resolve\("\."\)' | awk '
    NR == FNR { moved[$0]; next }
    { at = index($0, ":"); file = substr($0, 1, at - 1); said = substr($0, at + 1) }
    file in hit { next }
    said ~ /^Fs/ { hit[file]; print file; next }
    { gsub(/^"(\.\/)?|"$/, "", said); sub(/\$.*/, "", said); for (m in moved) if (index(m, said) == 1) { hit[file]; print file; break } }
  ' "$suite.moved" - | sort -u - "$suite.in" -o "$suite.in"
fi
# A changed test file that the whole run would not start (a package with its own tests) is named, not run.
comm -23 "$suite.in" <(sort -u "$suite") | sed 's/^/test.sh: not part of the suite: /'
targets=()
for f in ${sources[@]+"${sources[@]}"}; do while IFS= read -r t; do targets+=("$t"); done < <(asked "$f"); done
asks=${#targets[@]}
while IFS= read -r f; do targets+=("$f"); done < <(comm -12 "$suite.in" <(sort -u "$suite"))

echo "test.sh: $count files changed since $base: ${#sources[@]} sources, $((${#targets[@]} - asks)) test files beside what reaches them"
[ "$asks" -eq 0 ] || printf 'test.sh: asked for %s\n' "${targets[@]:0:asks}"
rc=0
run_blood --db "$DB" --format=tty test --list --all-reaching "${targets[@]}" > "$suite.list" 2>&1 || rc=$?
if [ -n "$only_list" ] || [ "$rc" -ne 0 ]; then cat "$suite.list"; exit "$rc"; fi
# A new choice of tests is compiled from nothing; the whole suite finds its last compile again. So a wide choice costs more than all.
picked="$(grep -oE 'picked=[0-9]+' "$suite.list" | tail -1 | cut -d= -f2)"
echo "test.sh: $picked tests can be reached"
if [ "$picked" -gt 1000 ]; then rm -rf "$suite" "$suite".*; whole "more than 1000 tests can be reached"; fi
run_blood --db "$DB" --format=tty test --all-reaching "${targets[@]}"
