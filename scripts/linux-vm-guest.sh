#!/usr/bin/env bash
# Only in the disposable Lima guest, as root under unshare -mpf --kill-child.
# Two Ubuntu userlands on the VM's ARM kernel: arm64 runs at full speed, amd64 through Rosetta.
# No container daemon or host share.
#   linux-vm-guest.sh MODE COMMIT PARTS ARCH [FILE...]  < source.tar.gz
set -Eeuo pipefail
trap 'echo "linux-vm: linux-vm-guest.sh failed in line $LINENO" >&2' ERR
mode=$1 commit=$2 parts=$3 arch=$4; shift 4
cd /opt
cat > source.tgz
mount --make-rprivate /
runner() { chroot "$root" /usr/bin/env -i HOME=/root PATH=/usr/local/bin:/usr/bin:/bin:/usr/sbin:/sbin "$@"; }
userland() {
    local deb=$1 sum=$2 base
    root=/opt/$deb
    if [[ ! -d $root ]]; then
        base=ubuntu-base-24.04.5-base-$deb.tar.gz
        curl -fsSL --retry 3 "https://cdimage.ubuntu.com/ubuntu-base/releases/24.04/release/$base" -o "$base"
        echo "$sum  $base" | sha256sum -c -
        rm -rf "$deb.new"
        mkdir "$deb.new"
        tar -xzf "$base" -C "$deb.new"
        mv "$deb.new" "$root"
        rm "$base"
    fi
    mkdir -p "$root/results"
    mount -t proc proc "$root/proc"
    mount --rbind /dev "$root/dev"
    mount --bind /sys "$root/sys"
    mount -t tmpfs tmpfs "$root/run"
    mount -t tmpfs tmpfs "$root/tmp"
    mount --bind "$results" "$root/results"
    cp --remove-destination /etc/resolv.conf "$root/etc/resolv.conf"
    runner uname -m
    # Raise the number with every change of the packages.
    if [[ ! -e $root/.provisioned-2 ]]; then
        runner bash -eu <<'INSTALL'
export DEBIAN_FRONTEND=noninteractive
printf '#!/bin/sh\nexit 101\n' >/usr/sbin/policy-rc.d
chmod +x /usr/sbin/policy-rc.d
apt-get update
apt-get install -y --no-install-recommends ca-certificates curl unzip file rsync git \
    clang lld pkg-config wayland-protocols libwayland-dev libxkbcommon-dev libxkbcommon-x11-dev \
    libx11-dev libxcb1-dev libfreetype-dev libharfbuzz-dev libfontconfig-dev libcairo2-dev \
    libpng-dev libvulkan-dev mesa-vulkan-drivers fonts-dejavu-core libclang-rt-18-dev \
    dbus-daemon libglib2.0-dev xvfb openbox xauth wmctrl xclip wl-clipboard sway \
    at-spi2-core libgtk-3-dev zsh
apt-get clean
id runner >/dev/null 2>&1 || useradd -m runner
INSTALL
        touch "$root/.provisioned-2"
    fi
}
arm64() { userland arm64 a91d5a93010193712d346d761372b7c9db6dfcf093893161c64ca107f05914f2; suite "$@"; }
amd64() { userland amd64 e77b6f10c2590cef872b33ee9f635a0e3fd1f57fb074c0e52b5c7f56147a0c86; suite "$@"; }
suite() {
    runner install -d -o runner -g runner /run/dbus
    rm -rf "$root/home/runner/source"
    runner install -d -o runner -g runner /home/runner/source
    runner runuser -u runner -- tar -xzf - -C /home/runner/source < source.tgz
    # shellcheck disable=SC2016
    runner runuser -u runner -- bash -c 'cd ~/source && exec bash scripts/linux-vm-suite.sh "$@"' bash "$@"
}

# Results of the whole suite and of single files lie apart: a look at one file does not end an interrupted run.
results=/opt/results/suite
if [[ $mode == files || $mode == desktop ]]; then results=/opt/results/$mode; fi
if [[ $mode == continue ]]; then
    if [[ $(cat "$results/run" 2>/dev/null) != "$commit $parts $arch" ]]; then
        echo "linux-vm: nothing to go on with: the last whole run was $(cat "$results/run" 2>/dev/null || echo none), this is $commit $parts $arch (commit, parts, system)." >&2
        exit 2
    fi
    rm -f "$results/stopped"
    mode=suite
else
    rm -rf "$results"
fi
mkdir -p "$results"
chmod 777 "$results"
echo "$commit $parts $arch" > "$results/run"

# One store for each toolchain; those of other toolchains, and the places used before, go.
tag=$(tar -xzOf source.tgz scripts/toolchain.sh | sed -n 's/^BLOOD_TAG="\([0-9.]*\)"$/\1/p')
for home in /opt/a??64/home/runner; do
    [[ -n $tag && -d $home ]] || continue
    rm -rf "$home/tree/.blood/store" "$home/.cache/blood"
    find "$home/blood" "$home/tree/.toolchain" -mindepth 1 -maxdepth 1 ! -name "$tag" -exec rm -rf {} + 2>/dev/null || true
    rm -rf "$home/blood/$tag/store/k2-tests"
    # What is left grows with every new commit. Past the limit it starts again from nothing.
    size=$(du -sm "$home/blood" 2>/dev/null | cut -f1 || true)
    if [[ ${size:-0} -gt ${VM_STORE_MB:-12000} ]]; then
        echo "linux-vm: the store in $home had $size MB and is emptied"
        rm -rf "$home/blood"
    fi
done
df -h / | tail -1

if [[ $arch == arm64 ]]; then name=aarch64 other=x86_64; else name=x86_64 other=; fi
# An error inside must end that system at once: "|| code=" would switch set -e off in it.
in_system() { set +e; (set -e; "$@"); code=$?; set -e; }
userland_name=${arch/x86_64/amd64}
case $mode in
    desktop) amd64 desktop; exit ;;
    files)
        printf '%s\n' "$name-build" "$name-files" > "$results/plan"
        in_system "$userland_name" files "$@" ;;
    suite)
        {
            echo "$name-build"
            for ((i = 1; i <= parts; i++)); do echo "$name-$i-of-$parts"; done
            if [[ -n $other ]]; then printf '%s\n' x86_64-build x86_64-c-tests; fi
        } > "$results/plan"
        in_system "$userland_name" suite "$parts"
        # The app that ships is x86_64: build it and run its C tests, whatever the parts said.
        if [[ -n $other && $code != 3 ]]; then in_system amd64 small; fi ;;
esac
echo
root=/opt/$userland_name
runner bash "/home/runner/tree/scripts/linux-vm-parts.sh" table /results || code=1
exit "$code"
