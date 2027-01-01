#!/usr/bin/env bash
# Build and test the Linux app from macOS (or any Docker host) in an Ubuntu 24.04
# container that mirrors the Linux check: native linux/arm64 on an ARM
# Mac (no emulation; ThreadSanitizer can map its shadow memory), linux/amd64 elsewhere.
#
#   scripts/linux-container.sh                 build the app, run the full Blood suite
#   scripts/linux-container.sh <test.blood>... build the app, run only these test files
#   scripts/linux-container.sh --no-tests      build the app only
#   scripts/linux-container.sh --exec CMD...   run CMD in the container's copy of the tree
#                                              (after a build; e.g. drive the headless app)
#
# The checkout is mounted read-only and copied into the Docker volume
# switchblade-linux-work, so the Linux toolchain, .blood/store, .build and the
# rewritten src/build_info.blood never touch the checkout (nor its .toolchain/).
# The exit status is the build's or the tests' own.
#
# Environment: SB_LINUX_ARCH=amd64|arm64 picks the container platform (default:
# the host's); SB_LINUX_JOBS (default 2) caps the container's CPUs and Blood's
# BLOOD_JOBS; SB_LINUX_OUT=<host dir> mounts that directory at /out (for
# screenshots and logs from --exec); SB_LINUX_VOLUME and SB_LINUX_IMAGE override
# the names.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
. "$ROOT/scripts/toolchain.sh"

command -v docker >/dev/null 2>&1 || { echo "linux-container.sh: docker not found (start OrbStack: orbctl start)." >&2; exit 1; }
docker info >/dev/null 2>&1 || { echo "linux-container.sh: Docker daemon not running (orbctl start)." >&2; exit 1; }

# wgpu-native: the exact URL and SHA-256 the Linux check pins.
WF="$ROOT/.github/workflows/linux.yml"
WGPU_URL="$(grep -oE 'https://github.com/gfx-rs/wgpu-native/releases/download/[^ ]*wgpu-linux-x86_64-release.zip' "$WF" | head -1)"
WGPU_SHA256="$(grep -E 'echo "[0-9a-f]{64}  \$RUNNER_TEMP/wgpu.zip"' "$WF" | grep -oE '[0-9a-f]{64}' | head -1)"
[ -n "$WGPU_URL" ] && [ -n "$WGPU_SHA256" ] || { echo "linux-container.sh: could not read the wgpu-native pin from $WF" >&2; exit 1; }
WGPU_VER="$(printf '%s' "$WGPU_URL" | sed -E 's|.*/download/v([^/]+)/.*|\1|')"

# Native arm64 uses the same wgpu-native release's aarch64 archive. Its SHA-256 is the
# digest GitHub lists for that release asset (the x86_64 digest there equals the pin above).
WGPU_ARM64_VER="29.0.1.1"
WGPU_ARM64_SHA256="015fcdf1dbae82e614a783cc38017e5399ae0927a889fe9b69c9b664bc61b47a"
case "${SB_LINUX_ARCH:-}" in
  "") case "$(uname -m)" in arm64|aarch64) ARCH=arm64 ;; *) ARCH=amd64 ;; esac ;;
  amd64|arm64) ARCH="$SB_LINUX_ARCH" ;;
  *) echo "linux-container.sh: SB_LINUX_ARCH must be amd64 or arm64" >&2; exit 1 ;;
esac
BLOOD_ARCH=linux-x86_64
if [ "$ARCH" = arm64 ]; then
  [ "$WGPU_VER" = "$WGPU_ARM64_VER" ] || { echo "linux-container.sh: wgpu-native pin moved to $WGPU_VER; update WGPU_ARM64_SHA256 from that release" >&2; exit 1; }
  WGPU_URL="${WGPU_URL%wgpu-linux-x86_64-release.zip}wgpu-linux-aarch64-release.zip"
  WGPU_SHA256="$WGPU_ARM64_SHA256"
  BLOOD_ARCH=linux-arm64
fi

# The tag names the pins and the Dockerfile's content, so an edit rebuilds the image.
DF_SUM="$(shasum -a 256 "$ROOT/scripts/linux-container.Dockerfile" 2>/dev/null || sha256sum "$ROOT/scripts/linux-container.Dockerfile")"
SUFFIX=""
[ "$ARCH" = arm64 ] && SUFFIX="-arm64"
IMAGE="${SB_LINUX_IMAGE:-switchblade-linux:blood-$BLOOD_TAG-wgpu-$WGPU_VER-${DF_SUM:0:12}$SUFFIX}"
VOLUME="${SB_LINUX_VOLUME:-switchblade-linux-work$SUFFIX}"
JOBS="${SB_LINUX_JOBS:-2}"

MODE=build
TESTS=()
EXEC=()
while [ $# -gt 0 ]; do
  case "$1" in
    --no-tests) MODE=build-only; shift ;;
    --exec) shift; MODE=exec; EXEC=("$@"); break ;;
    -h|--help) sed -n '2,21p' "$0"; exit 0 ;;
    *) TESTS+=("$1"); shift ;;
  esac
done

if ! docker image inspect "$IMAGE" >/dev/null 2>&1; then
  ctx="$(mktemp -d "${TMPDIR:-/tmp}/sb-linux-ctx.XXXXXX")"
  trap 'rm -rf "$ctx"' EXIT
  cp "$ROOT/scripts/linux-container.Dockerfile" "$ctx/Dockerfile"
  cp "$ROOT/scripts/toolchain.sh" "$ROOT/scripts/install-toolchain.sh" "$ctx/"
  docker build --platform "linux/$ARCH" -t "$IMAGE" --build-arg BLOOD_ARCH="$BLOOD_ARCH" \
    --build-arg WGPU_URL="$WGPU_URL" --build-arg WGPU_SHA256="$WGPU_SHA256" "$ctx"
fi

# Inner script: sync the tree, then build and test with the image's toolchain.
INNER='
set -euo pipefail
rsync -a --delete --exclude /.git --exclude /.toolchain --exclude /.build --exclude /.blood \
  --exclude /std --exclude /libs/ui/.build --exclude "*.publish.lock" /src/ /work/tree/
cd /work/tree
export SWITCHBLADE_BLOOD="$(echo /opt/blood/.toolchain/*/blood)"
export SWITCHBLADE_HOME=/work/home SWITCHBLADE_HEADLESS=1
mkdir -p "$SWITCHBLADE_HOME"
if [ "$SB_MODE" = exec ]; then exec "$@"; fi
SWITCHBLADE_RUN_TESTS=0 bash scripts/build-linux.sh
.build/switchblade --demo --motion-trace >/dev/null
echo "linux-container: build OK ($(.build/switchblade --version))"
if [ "$SB_MODE" = build-only ]; then exit 0; fi
bash scripts/test.sh "$@"
'

TTY=()
[ -t 1 ] && TTY=(-t)
MOUNTS=(-v "$ROOT:/src:ro" -v "$VOLUME:/work")
if [ -n "${SB_LINUX_OUT:-}" ]; then
  mkdir -p "$SB_LINUX_OUT"
  MOUNTS+=(-v "$(cd "$SB_LINUX_OUT" && pwd):/out")
fi
ARGS=()
if [ "$MODE" = exec ]; then ARGS=(${EXEC[@]+"${EXEC[@]}"}); else ARGS=(${TESTS[@]+"${TESTS[@]}"}); fi
set +e
docker run --rm ${TTY[@]+"${TTY[@]}"} --platform "linux/$ARCH" --cpus "$JOBS" \
  "${MOUNTS[@]}" -e SB_MODE="$MODE" -e BLOOD_JOBS="$JOBS" \
  "$IMAGE" bash -c "$INNER" bash ${ARGS[@]+"${ARGS[@]}"}
rc=$?
set -e
echo "linux-container.sh: exit $rc" >&2
exit "$rc"
