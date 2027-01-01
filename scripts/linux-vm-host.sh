#!/usr/bin/env bash
# On the Mac that runs the VM, inside ~/keystack-linux-vm. lockf serializes VM users, not uploads.
set -euo pipefail
export HOME=$PWD LIMA_HOME=$PWD/lima
case $1 in
    status)
        limactl list; du -sh .
        if [[ -f active ]]; then grep -a '^linux-vm: ' "$(<active)/output" || true; fi
        exit ;;
    stop) if [[ -f lima/ks/lima.yaml ]]; then limactl stop ks; fi; exit ;;
esac
job=$1; shift
printf "%s\n" "$job" > active
finish() {
    local result=$?
    trap - EXIT HUP INT TERM
    if [[ -f lima/ks/lima.yaml ]]; then
        limactl stop ks && rm -f active || result=1
    fi
    exit "$result"
}
trap finish EXIT
trap 'exit 130' INT HUP TERM
if [[ -f lima/ks/lima.yaml ]]; then
    # An older VM gets the size of linux-vm.yaml.
    memory=$(sed -n 's/^memory: *//p' "$job/linux-vm.yaml")
    if [[ $(sed -n 's/^memory: *//p' lima/ks/lima.yaml) != "$memory" ]]; then
        limactl edit --tty=false --memory="${memory%GiB}" ks
    fi
    limactl start --tty=false ks
else
    limactl start --tty=false --mount-none --name=ks "./$job/linux-vm.yaml"
fi
guest() { limactl shell --workdir /tmp ks "$@"; }
guest tee /tmp/guest.sh < "$job/linux-vm-guest.sh" >/dev/null
cat "$job"/chunk* | guest sudo -n unshare -mpf --kill-child bash /tmp/guest.sh "$@"
