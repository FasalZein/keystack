#!/usr/bin/env bash
# Separate workspace: do not add the VM or its test suite to launcher builds.
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
source "$ROOT/scripts/toolchain.sh"
ensure_std_store
# A second workspace: the launcher's own store must not be bound to it.
unset BLOOD_DB
stage="$ROOT/.build/exthost"
mkdir -p "$stage"
cd "$stage"
cat "$ROOT"/libs/psychoscript/{core/LICENSE,regex/LICENSE,regex/UNICODE-LICENSE.txt} > LICENSE.psychoscript
rm -rf core regex libs/plugin libs/recipe worker expected
mkdir -p libs worker expected
cp -R "$ROOT"/libs/psychoscript/{core,regex} .
cp -R "$ROOT/libs/plugin" "$ROOT/libs/recipe" libs/
for f in "$ROOT"/src/exthost/*.blood.in; do
    [[ $f == */oracle.blood.in || $f == */process_tests.blood.in || $f == */bench.blood.in ]] || cp "$f" "worker/$(basename "$f" .in)"
done
cp "$ROOT"/src/exthost/{wire,sandbox_*}.c worker/
# The editor type table is also the worker's numeric operation registry.
{
    echo 'namespace exthost'
    echo 'priv fn numeric_name(n: u64) -> Option<str> {'
    awk '/^\/\/ @ts   [0-9]+:/ { sub(/:$/, "", $3); sub(/;$/, "", $6); print "    if n == " $3 " { return .Some(" $6 ") }" }' worker/calls.blood
    echo '    .None'
    echo '}'
} > worker/operations.blood
if [[ ${1:-} == test ]]; then
    for f in worker/sandbox_*.c; do
        { echo '#define JS_PROBE'; cat "$f"; } > "$f.tmp"
        mv "$f.tmp" "$f"
    done
fi
cp "$ROOT/src/exthost/oracle.blood.in" expected/main.blood
echo 'Package { name: "expected", entry: "expected.main", deps: [Dep { name: "plugin" }], caps: [.Stdio] }' > expected/package.blood
echo 'Workspace { members: ["core", "regex", "libs/plugin", "libs/recipe", "worker", "expected"] }' > workspace.blood
case "$(uname -s)" in
  MINGW*|MSYS*|CYGWIN*)
    "$BLOOD" build exthost.main -o worker-bin.exe
    if [[ ${1:-} == test ]]; then
        echo demo > worker-bin.exe.canary
        pwsh.exe -NoProfile -File "$ROOT/src/exthost/test-win.ps1"
        "$ROOT/src/exthost/integration.sh"
    fi
    exit 0 ;;
esac
"$BLOOD" build exthost.main -o worker-bin
"${CC:-cc}" -O2 -Wall -Wextra -Werror "$ROOT/src/exthost/supervise.c" -o supervise
if [[ ${1:-} == test ]]; then
    "$BLOOD" build expected.main -o oracle
    "$ROOT/src/exthost/test.sh"
    "$ROOT/src/exthost/integration.sh"
    if [[ ${2:-} == core ]]; then "$BLOOD" test core/src/; fi
fi
