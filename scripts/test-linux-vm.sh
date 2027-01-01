#!/usr/bin/env bash
# scripts/test-linux-vm.sh [file.blood ... | continue | desktop | status | stop]
# No word: the whole suite in parts on Linux arm64, then the x86_64 app and its C tests.
# continue: the parts that an interrupted whole run of this commit left.
# SB_VM_PARTS (default 8) sets the number of parts, SB_VM_ARCH=x86_64 runs all of it through Rosetta.
# The VM runs on this Mac: Apple silicon, Nix, Rosetta, about 50 GB of disk and 56 GB of memory.
# SB_VM_HOST=NAME runs it on another such Mac instead, reached with the command-line tool hc.
# SB_VM_LOGS (default .build/linux-vm) is the folder for the logs.
set -euo pipefail
cd "$(dirname "$0")/.."
base=keystack-linux-vm
pin=github:NixOS/nixpkgs/c844c734907996d0ba3628f9b4815934b41e6248#lima
where=${SB_VM_HOST:-}
# Paths are below the home folder of the Mac that runs the VM.
if [[ -n $where ]]; then
    command -v hc >/dev/null || { echo 'SB_VM_HOST needs the command-line tool hc; without SB_VM_HOST the VM runs on this Mac' >&2; exit 2; }
    remote() { hc exec --on "$where" --timeout 120 -- "$@"; }
    put() { hc file write --on "$where" "$1" >/dev/null; }
    get() { hc file read --on "$where" "$1"; }
else
    command -v nix >/dev/null || { echo 'The Linux VM needs Nix (https://nixos.org/download) on this Mac' >&2; exit 2; }
    remote() { (cd "$HOME" && "$@"); }
    put() { cat > "$HOME/$1"; }
    get() { cat "$HOME/$1"; }
fi
mode=suite parts=${SB_VM_PARTS:-8} arch=${SB_VM_ARCH:-arm64}
[[ $parts =~ ^[1-9][0-9]?$ ]] || { echo 'SB_VM_PARTS is a number from 1 to 99' >&2; exit 2; }
[[ $arch == arm64 || $arch == x86_64 ]] || { echo 'SB_VM_ARCH is arm64 or x86_64' >&2; exit 2; }
case "${1:-}" in
    status|stop|desktop|continue) mode=$1; shift; [[ $# == 0 ]] || exit 2 ;;
    ?*) mode=files; for f in "$@"; do
        if [[ $f == -* || $f != *.blood ]] || ! git cat-file -e "HEAD:$f"; then
            echo "Not a committed test: $f" >&2; exit 2
        fi
    done ;;
esac
stage=$(mktemp -d "${PI_SCRATCH:-${TMPDIR:-/tmp}}/ksvm.XXXXXXXX")
job=ksvm-$(printf '%s' "${stage##*.}" | tr 'A-Z' 'a-z')
host=(nix shell "$pin" -c bash "$job/linux-vm-host.sh")
log=
cleanup() {
    # An interrupted run keeps what its parts said.
    if [[ -n $log && ! -s $log ]]; then get "$base/$job/output" > "$log" || true; fi
    rm -rf "$stage"
    remote rm -rf "$base/$job" >/dev/null || true
}
remote bash -c 'umask 077; mkdir -p "$1" && mkdir "$1/$2"' bash "$base" "$job"
trap cleanup EXIT
upload() { put "$base/$job/${1##*/}" < "$1"; }
commit=$(git rev-parse HEAD)
for script in linux-vm-host.sh linux-vm-guest.sh linux-vm.yaml; do
    git show "$commit:scripts/$script" > "$stage/$script"
    upload "$stage/$script"
done
if [[ $mode == status || $mode == stop ]]; then
    remote bash -c 'cd "$1" || exit; shift; exec "$@"' bash "$base" "${host[@]}" "$mode"
    exit
fi
if [[ -n $(git status --porcelain) ]]; then
    echo 'Only the commit is sent; staged, unstaged and untracked edits are NOT included:' >&2
    git status --short >&2
fi
if [[ -z $where ]]; then
    need=$(sed -n 's/^memory: *\([0-9]*\)GiB/\1/p' "$stage/linux-vm.yaml")
    have=$(($(sysctl -n hw.memsize) >> 30))
    if ((have < need + 16)); then echo "The VM takes $need GiB of memory and macOS needs 16 beside it; this Mac has $have" >&2; exit 2; fi
fi
logs=${SB_VM_LOGS:-$PWD/.build/linux-vm}
mkdir -p "$logs"
log="$logs/$commit-$job.log"
echo "Linux VM: $commit ($mode); log $log"
git archive --format=tar.gz "$commit" | split -b 6000000 - "$stage/chunk"
for f in "$stage"/chunk*; do upload "$f"; done
if [[ -z $where ]]; then
    # lockf: one user of the VM at a time. The host script stops the VM when it ends, also after Ctrl+C.
    code=0
    (cd "$HOME/$base" && lockf -kt 0 run.lock "${host[@]}" "$job" "$mode" "$commit" "$parts" "$arch" "$@") 2>&1 | tee "$log" || code=$?
    exit "$code"
fi
# A remote hc run buffers output until exit. Observe the live terminal and copy
# the host's tee log separately: screen history is neither complete nor verbatim.
terminal="$where/$job"
hc run --on "$where" --bg --no-notify --name "$job" -- bash -c '
    cd "$1" || exit; shift
    log=$1/output; shift
    set -o pipefail
    lockf -kt 0 run.lock "$@" 2>&1 | tee "$log"
' bash "$base" "$job" "${host[@]}" "$job" "$mode" "$commit" "$parts" "$arch" "$@" >/dev/null
# Only this shell owns the write end. Even SIGKILL of the local wrapper closes
# it, asking the named job (not a competing VM user) to run its EXIT trap.
mkfifo "$stage/watch"
(
    trap '' INT TERM HUP
    if ! read -r _; then hc interrupt "$terminal" >&2 || true; fi
    # Ctrl+C can terminate lockf and tee before the host EXIT trap runs. Take
    # the same lock and recover only if the interrupted job still owns the VM.
    hc exec --on "$where" --cwd "$base" --timeout 100 -- lockf -kt 30 run.lock bash -c '
        [[ -f active && $(<active) == $1 ]] || exit 0
        export HOME=$PWD LIMA_HOME=$PWD/lima
        nix shell "$2" -c limactl stop ks && rm -f active
    ' bash "$job" "$pin"
) < "$stage/watch" &
watcher=$!
exec 8> "$stage/watch"
trap 'exit 130' INT TERM HUP
hc attach --observe --history 100 "$terminal" 8>&- </dev/null &
wait $!
result=$(hc get "$terminal" 8>&- | jq -er 'select(.state == "finished") | .exit_code // 1')
echo complete >&8
wait "$watcher"
get "$base/$job/output" > "$log"
hc rm "$terminal" >/dev/null
exit "$result"
