#!/usr/bin/env bash
# Measure one-shot dispatch (request already serialized); no UI or rendering.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
"$here/integration.sh" bench
cd "$here/../../.build/exthost"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
export HOME="$tmp"
{
    printf 'ts\0%s\0az\0\0\0' "$(<"$here/colors.permissions")"
    dd if="$here/colors.ts" 2>/dev/null
} > "$tmp/request"
wc -c worker-bin supervise
for ((i=0; i<50; i++)); do
    EXT_BENCH=1 ./supervise ./worker-bin < "$tmp/request" > "$tmp/response" 2>> "$tmp/metrics"
    { printf z; dd if="$tmp/response" 2>/dev/null; } | ./oracle
done
for column in 1 2 3; do
    cut -d' ' -f"$column" "$tmp/metrics" | sort -t= -k2,2n |
        awk -F= 'NR==25 { print "p50", $0 } NR==48 { print "p95", $0 } NR==50 { print "max", $0 }'
done
