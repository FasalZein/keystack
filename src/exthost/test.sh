#!/usr/bin/env bash
# No installed extensions or real user data. Run via build.sh test.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
cd "$here/../../.build/exthost"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
export HOME="$tmp"
if [[ $(uname -s) == Darwin ]]; then
    "${CC:-cc}" -Wall -Wextra -Werror -O2 "$here"/{sandbox_posix,footprint_mac}.c -o "$tmp/memory"
    "$tmp/memory"
fi

sample() {
    printf 'ts\0%s\0%s\0%s\0%s\0' "$(<"$here/colors.permissions")" "$1" "$2" "$3"
    dd if="$here/colors.ts" 2>/dev/null
}
run() { ./supervise ./worker-bin; }
check() {
    local expected=$1
    shift
    { printf '%s' "$expected"; sample "$@" | run; } | ./oracle
}
check a '' '' ''
check z AZ '' ''
check e green '' ''
check d AZ show Azure
{ printf 'z'; printf 'js\0\0\0\0\0return [["Azure","Azure","show","Show color"]];' | run; } | ./oracle
echo 'PASS: ABI v1 lists (all, search, empty), detail action, plain JS'

reject() {
    local why=$1 binary=$2
    if ./supervise "$binary" >"$tmp/out" 2>"$tmp/err"; then
        echo "Unexpected success, wanted $why" >&2; exit 1
    fi
    if [[ -s "$tmp/out" ]] || ! grep -Eq "$why" "$tmp/err"; then
        echo "Expected no output and $why, got $(<"$tmp/err")" >&2; exit 1
    fi
    echo "PASS: $(<"$tmp/err")"
}
bad() { printf 'js\0%s\0\0\0\0%s' "$1" "$2" | reject "$3" ./worker-bin; }
bad '' 'return demoColors();' ExecutionFailure
bad demoColors 'return demoColors("other");' PermissionDenied
bad filesystem 'return [];' 'Unknown permission'
for fn in 'fetch("https://example.invalid/")' 'require("fs")' 'process.exit()' 'Deno.readFile("demo")'; do
    bad demoColors "return $fn;" ExecutionFailure
done
bad '' 'while (true) {}' 'StepExceeded|TimeoutExceeded'
bad '' 'let s = "a"; for(let i=0; i<40; i++) s += s; return s;' MemoryLimitExceeded
bad '' 'return [["x", "X", "a", "A"], ["x", "Y", "a", "A"]];' 'Invalid view'
printf 'js\0' | reject 'Incomplete header' ./worker-bin
# A process-level fault is injected in a disposable test double, not via a guest capability.
printf '%s\n' '#!/bin/sh' 'printf +partial' 'kill -KILL $$' > "$tmp/crash"
printf '%s\n' '#!/bin/sh' 'exec 1>&-' 'while :; do :; done' > "$tmp/hang"
chmod +x "$tmp/crash" "$tmp/hang"
reject 'worker crashed' "$tmp/crash" </dev/null
reject 'worker timed out' "$tmp/hang" </dev/null
check z az '' ''
echo 'PASS: clean search after crash and watchdog termination'
