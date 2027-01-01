#!/usr/bin/env bash
# Run unprivileged in one of the two isolated filesystems of the VM, from the unpacked commit.
#   linux-vm-suite.sh suite N        build, then the whole suite in N parts
#   linux-vm-suite.sh files FILE...  build, then these test files
#   linux-vm-suite.sh small          build and the C tests
#   linux-vm-suite.sh desktop        the virtual desktop, on the last build
# Sources, toolchain, store and build output stay on the disk; rsync removes sources that are gone.
set -euo pipefail
mode=$1; shift
mkdir -p "$HOME/tree" "$HOME/profile"
rsync -a --delete --exclude /.toolchain --exclude /.build --exclude /.blood \
    --exclude /libs/ui/.build ./ "$HOME/tree/"
cd "$HOME/tree"
# shellcheck disable=SC2034 # toolchain.sh reads it
ROOT=$PWD
. scripts/toolchain.sh
. scripts/linux-vm-parts.sh
export BLOOD_JOBS=${VM_JOBS:-4} SWITCHBLADE_HOME="$HOME/profile" SWITCHBLADE_HEADLESS=1
export BLOOD_DB="$HOME/blood/$BLOOD_TAG/store" BLOOD_CACHE_DIR="$HOME/blood/$BLOOD_TAG/cache"
mkdir -p "$BLOOD_DB" "$BLOOD_CACHE_DIR"
if [[ ! -x $BLOOD ]]; then bash scripts/install-toolchain.sh; fi
file "$BLOOD"
"$BLOOD" --version
arch=$(uname -m)
url=$(grep -oE 'https://github.com/gfx-rs/wgpu-native/releases/download/[^ ]*wgpu-linux-x86_64-release.zip' .github/workflows/linux.yml | head -1)
if [[ $arch == x86_64 ]]; then
    sha=$(grep -E 'echo "[0-9a-f]{64}  \$RUNNER_TEMP/wgpu.zip"' .github/workflows/linux.yml | grep -oE '[0-9a-f]{64}' | head -1)
else
    # linux-container.sh holds the sum of the ARM archive of the same release.
    url=${url/x86_64/aarch64}
    sha=$(sed -n 's/^WGPU_ARM64_SHA256="\(.*\)"$/\1/p' scripts/linux-container.sh)
fi
export WGPU_NATIVE_PREFIX="$HOME/wgpu-$sha"
if [[ ! -d $WGPU_NATIVE_PREFIX ]]; then
    curl -fsSL --retry 3 "$url" -o /tmp/wgpu.zip
    echo "$sha  /tmp/wgpu.zip" | sha256sum -c -
    unzip -qo /tmp/wgpu.zip -d /tmp/wgpu
    cp -r /tmp/wgpu "$HOME/wgpu-stage-$$"
    mv "$HOME/wgpu-stage-$$" "$WGPU_NATIVE_PREFIX"
fi
if [[ $mode == desktop ]]; then exec bash tests/desktop_linux.sh; fi

build() {
    SWITCHBLADE_RUN_TESTS=0 bash scripts/build-linux.sh
    .build/switchblade --demo --motion-trace >/dev/null
    echo "linux-vm: build OK ($(.build/switchblade --version))"
    echo "linux-vm: glibc symbols, newest last:"
    objdump -T .build/switchblade | awk '/\*UND\*/ && /GLIBC_/ {print $(NF-1), $NF}' | sort -V | tail -12
}
export -f build
# However this script ends, the compiler does not go on beside the next system.
trap 'if [[ -n $part_pid ]]; then kill "$part_pid" 2>/dev/null || true; fi' EXIT
# The build is never skipped: another run may have changed the tree since.
part "$arch-build" bash -euo pipefail -c build
part_ok "$arch-build" || exit 0
case $mode in
    small) part "$arch-c-tests" bash scripts/test-native.sh ;;
    files) part "$arch-files" bash scripts/test.sh "$@" ;;
    suite)
        for ((i = 1; i <= $1; i++)); do
            if part_done "$arch-$i-of-$1"; then echo "linux-vm: $arch-$i-of-$1 has its result already"; continue; fi
            TEST_SHARD=$i/$1 part "$arch-$i-of-$1" bash scripts/test.sh
            # The linked test programs: gigabytes per part, and no later part runs them.
            rm -rf "$BLOOD_DB/k2-tests"
        done ;;
esac
