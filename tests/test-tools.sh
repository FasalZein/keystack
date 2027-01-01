#!/usr/bin/env bash
# Checks scripts/test-proof.sh and scripts/test-changed.sh in a throwaway clone with a stand-in for the compiler: 15 seconds.
# What the compiler itself answers is not checked here.
set -euo pipefail
cd "$(dirname "$0")/.."
work="$(mktemp -d "${TMPDIR:-/tmp}/sb-test-tools.XXXXXX")"
trap 'rm -rf "$work"' EXIT
git clone -q --shared . "$work/repo"
for f in scripts/test.sh scripts/test-proof.sh scripts/test-changed.sh scripts/lib/test-files.sh; do cp "$f" "$work/repo/$f"; done
cd "$work/repo"
unset TEST_SHARD SWITCHBLADE_PROOFS BLOOD_DB
export BLOOD_STD_STORE="$work/std" SWITCHBLADE_BLOOD="$work/blood" LOG="$work/green" MACOSX_DEPLOYMENT_TARGET=15.0
mkdir -p "$work/std/k2-std"; echo std > "$work/std/sysroot.k2"
cat > "$work/blood" <<'E'
#!/bin/bash
case "$*" in
  *' test --'*) shift 4; printf 'target %s\n' "$@"; echo "ok listed=9 picked=${PICKED:-9}"; exit "${LIST_RC:-0}" ;;
  *' test '*) cat "$LOG"; [ -z "${TOUCH:-}" ] || echo "// x" >> src/main.blood; exit "${RC:-0}" ;;
esac
E
chmod +x "$work/blood"
for f in test-native build-translate-mac blood-feedback; do printf '#!/bin/bash\n' > "scripts/$f.sh"; done
g() { git -c user.name=t -c user.email=t@t -c commit.gpgsign=false "$@"; }
g add -A; g commit -qm base
last='listed=0 picked=3 executed=2 passed=3 failed=0 skipped=0 refused=0 cached=1'
printf 'a (depth 0, Direct) native\n  pass cases=1\nb (depth 0, Direct) vm\n  pass cases=8\nc (depth 0, Direct) native\n  pass cases=1\nok %s\n' "$last" > "$LOG"
sed 's/^ok //; s/passed=3 failed=0/passed=2 failed=1/; 2s/pass/fail/' "$LOG" > "$work/red"
sed '1,2d' "$LOG" > "$work/short"

bad=0
is() { # NAME WANTED-EXIT WANTED-WORDS COMMAND...
  local name="$1" exit="$2" words="$3" out rc=0; shift 3
  out="$("$@" 2>&1)" || rc=$?
  if [ "$rc" = "$exit" ] && grep -qF -- "$words" <<< "$out"; then return; fi
  echo "FAIL $name: exit $rc, wanted $exit and '$words'"; tail -3 <<< "$out"; bad=1
}
proved() { is "$1" "$2" "$3" ./scripts/test.sh --proved; git checkout -q .; git clean -fdq; }
none() { if ls .git/test-proofs/*.gz >/dev/null 2>&1; then echo "FAIL $1 left a record"; bad=1; rm .git/test-proofs/*.gz; fi; }

is "a tree without a run" 1 "no green run" ./scripts/test.sh --proved
is "no BASE and no record" 2 "name the commit" ./scripts/test.sh --changed
is "a red run" 1 "failed=1" env LOG="$work/red" RC=1 ./scripts/test.sh; none "a red run"
is "a red log with a good exit" 0 "not green" env LOG="$work/red" ./scripts/test.sh; none "a red log"
is "a log that misses a test" 0 "does not show 3" env LOG="$work/short" ./scripts/test.sh; none "a short log"
is "a part of the suite" 0 "part 1 of 2" env TEST_SHARD=1/2 ./scripts/test.sh; none "a part"
is "a file that changes during the run" 0 "changed while it ran" env TOUCH=1 ./scripts/test.sh; none "a changed tree"; git checkout -q .
is "a green run" 0 "green run kept" ./scripts/test.sh
proved "the same tree" 0 "PROVED: 3 tests"
echo x >> docs/STUDIO.md; proved "a page no test reads" 0 "PROVED"
echo x >> docs/PARTS.md; proved "a page a test reads" 1 "no green run"
echo x >> src/main.blood; proved "a source" 1 "no green run"
echo x >> assets/new.txt; proved "a new file" 1 "no green run"
chmod -x scripts/build.sh; proved "a script without its right to run" 1 "no green run"
one="$(ls .git/test-proofs/*.gz)"; cp "$one" "$work/good"
edit() { gunzip -c "$work/good" | sed "$1" | gzip > "$one"; }
edit 's/^passed: 3/passed: 4/'; proved "an edited number" 1 "was edited"
edit 's/^b (depth/z (depth/'; proved "an edited log" 1 "log in the record was edited"
edit 's/^tree: ./tree: z/'; proved "another tree" 1 "was edited"
head -c 200 "$work/good" > "$one"; proved "half a record" 1 "damaged"
cp "$work/good" "$one"; echo '#' >> "$work/blood"; proved "another compiler" 1 "another compiler"; sed -i.old '$d' "$work/blood"
rm "$one"; is "a record from another Mac" 0 PROVED ./scripts/test.sh --proved "$work/good"
proved "that record is kept" 0 PROVED

changed() { is "$1" 0 "$2" ./scripts/test.sh --changed --list; g reset -q --hard; git clean -fdq; }
changed "nothing changed" "0 files changed"
echo x >> docs/STUDIO.md; changed "a page" "none that a test can see"
echo x >> scripts/build.sh; changed "a script" "everything runs"
echo x >> libs/switchblade_host/host_test.c; changed "C" "everything runs"
git rm -q src/calc/roman.blood; changed "a file that is gone" "everything runs"
git mv src/calc/roman.blood src/calc/roman2.blood; changed "a new name" "everything runs"
echo x >> src/package.blood; changed "a package file" "everything runs"
printf '\n' >> src/calc/roman_tests.blood; changed "a test file" "target src/calc/roman_tests.blood"
echo 'priv const ZZ: u8 = 1' >> src/calc/roman.blood; changed "a constant" "target src/calc/roman.blood"
sed -i.old "s/'m' => 1000/'m' => 1001/" src/calc/roman.blood; rm src/calc/roman.blood.old; changed "the inside of a function" "target switchblade.roman_value"
sed -i.old "s/'m' => 1000/'m' => 1001/" src/calc/roman.blood; rm src/calc/roman.blood.old; changed "tests that read sources" "target src/widgets/widgets_tests.blood"
echo 'priv const ZZ: u8 = 1' >> src/calc/roman.blood
is "a narrow choice" 0 "9 tests can be reached" ./scripts/test.sh --changed
is "a wide choice" 0 "everything runs: more than 1000" env PICKED=1001 ./scripts/test.sh --changed
is "a tree that does not compile" 1 "target" env LIST_RC=1 ./scripts/test.sh --changed
# The library that spares tests the flush of the drive must never come into a build: test.sh alone knows its name.
named="$(grep -rlE 'quick[-_]sync|DYLD_INSERT' scripts src libs tools --include='*.sh' --include='*.blood' --include='*.toml' | grep -v '^src/host/full_sync_tests.blood$' || true)"
if [ "$named" != scripts/test.sh ]; then echo "FAIL quick sync is named outside test.sh: $named"; bad=1; fi
[ "$bad" = 0 ] && echo "test tools: every check passed"
exit "$bad"
