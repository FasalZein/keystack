#!/usr/bin/env bash
# The parts of a Linux run (sourced by linux-vm-suite.sh; tests/linux-vm-parts.sh checks it).
# Each part is a program of its own. Its line in $RESULTS is written when it ends, a red part does
# not stop the next, and a part without a line is still to do.
#   part NAME COMMAND...    run one part, with a limit on its time and a watch on the disk
#   part_done NAME          0 when the part has its line already
#   part_ok NAME            0 when it was green
#   linux-vm-parts.sh table DIR    all planned parts; exit 1 when one is red or missing
RESULTS=${RESULTS:-/results}
# The running part, for the EXIT trap of the script.
# shellcheck disable=SC2034
part_pid=

free_gb() { df -Pk "$HOME" | awk 'NR==2 {print int($4/1048576)}'; }
# One sentence, kept for the table, and out: a compiler on a full disk works for hours and writes nothing.
enough_disk() {
    local free
    free=$(free_gb)
    [[ $free -ge $1 ]] && return
    echo "Stopped: the disk of the virtual machine has only $free GB free, and this needs $1 GB." | tee "$RESULTS/stopped" >&2
    return 3
}
# A process may end between the listing and the reading, so cat may fail.
memory_mb() { { cat /proc/[0-9]*/status 2>/dev/null || true; } | awk '/^VmRSS:/ {n += $2} END {print int(n/1024)}'; }
part_done() { [[ -f $RESULTS/$1.result ]]; }
part_ok() { [[ $(cut -f2 "$RESULTS/$1.result" 2>/dev/null) == ok ]]; }
part() {
    local name=$1 log=$RESULTS/$1.log start=$SECONDS peak=0 now code=0 state=ok pid stream ticks=0 sums
    shift
    enough_disk "${VM_START_GB:-10}" || exit
    echo "linux-vm: $name starts"
    : > "$log"
    # timeout leads a process group, so ending it ends the compiler and its children.
    timeout -k 20 "${VM_PART_SECONDS:-3600}" "$@" > "$log" 2>&1 < /dev/null &
    pid=$!
    part_pid=$pid
    tail -n +1 -f --pid="$pid" "$log" &
    stream=$!
    while kill -0 "$pid" 2>/dev/null; do
        now=$(memory_mb)
        if [[ $now -gt $peak ]]; then peak=$now; fi
        if ((ticks++ % 5 == 0)) && ! enough_disk "${VM_STOP_GB:-3}"; then
            kill "$pid" 2>/dev/null || true
            wait "$pid" "$stream" || true
            exit 3
        fi
        sleep 1
    done
    wait "$pid" || code=$?
    part_pid=
    wait "$stream" || true
    case $code in
        0) ;;
        124) state='RED (time limit)' ;;
        137) state='RED (killed, memory?)' ;;
        *) state="RED (exit $code)" ;;
    esac
    # Blood's last line: [ok] listed=0 picked=14 executed=14 passed=14 failed=0 ...
    sums=$(grep -aoE 'passed=[0-9]+ failed=[0-9]+' "$log" | tail -1 | tr -dc '0-9 ' || true)
    printf '%s\t%s\t%s\t%s\t%s\n' "$name" "$state" "$((SECONDS - start))" "$peak" "${sums:-- -}" > "$RESULTS/$name.new"
    mv "$RESULTS/$name.new" "$RESULTS/$name.result"
    echo "linux-vm: $name: $state, $((SECONDS - start)) s, $peak MB, $(free_gb) GB of disk free"
}
parts_table() {
    local name state seconds peak sums red=0
    printf 'linux-vm: %-16s %-22s %7s %9s %7s %7s\n' part result seconds 'MB peak' passed failed
    while read -r name; do
        if [[ -f $1/$name.result ]]; then
            IFS=$'\t' read -r name state seconds peak sums < "$1/$name.result"
        else
            state='not run' seconds=- peak=- sums='- -'
        fi
        [[ $state == ok ]] || red=1
        # shellcheck disable=SC2086 # two numbers
        printf 'linux-vm: %-16s %-22s %7s %9s %7s %7s\n' "$name" "$state" "$seconds" "$peak" $sums
    done < "$1/plan"
    if [[ -f $1/stopped ]]; then echo "linux-vm: $(<"$1/stopped")"; fi
    return "$red"
}
if [[ ${1:-} == table && ${BASH_SOURCE[0]} == "$0" ]]; then parts_table "$2"; fi
