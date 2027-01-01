# Linux x86_64 or arm64 build and test image for scripts/linux-container.sh.
# Mirrors the job in .github/workflows/linux.yml (ubuntu-24.04, the
# same apt packages, wgpu-native and the pinned Blood toolchain), plus lavapipe
# (mesa-vulkan-drivers) so the headless wgpu tests and screenshots render.
FROM ubuntu:24.04

ARG DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends \
      ca-certificates curl unzip file rsync python3 git \
      clang lld pkg-config wayland-protocols \
      libwayland-dev libxkbcommon-dev libxkbcommon-x11-dev libx11-dev \
      libxcb1-dev libfreetype-dev libharfbuzz-dev libfontconfig-dev \
      libcairo2-dev libpng-dev libvulkan-dev \
      mesa-vulkan-drivers fonts-dejavu-core \
    && rm -rf /var/lib/apt/lists/*

ARG WGPU_URL
ARG WGPU_SHA256
RUN test -n "$WGPU_URL" && test -n "$WGPU_SHA256" \
    && curl -fsSL --retry 3 "$WGPU_URL" -o /tmp/wgpu.zip \
    && echo "$WGPU_SHA256  /tmp/wgpu.zip" | sha256sum -c - \
    && mkdir -p /tmp/wgpu /usr/local/include /usr/local/lib \
    && unzip -qo /tmp/wgpu.zip -d /tmp/wgpu \
    && cp -r /tmp/wgpu/include/webgpu /usr/local/include/ \
    && cp /tmp/wgpu/lib/libwgpu_native.a /usr/local/lib/ \
    && rm -rf /tmp/wgpu /tmp/wgpu.zip

# GitHub's ubuntu-24.04 runner ships the compiler-rt sanitizer runtimes; the
# Ubuntu clang package does not, and scripts/test-summon-keys.sh links ASan,
# UBSan and TSan. (Under Rosetta on Apple silicon TSan itself cannot map its
# shadow memory and aborts: that check only passes on a real x86_64 host.)
RUN apt-get update && apt-get install -y --no-install-recommends libclang-rt-18-dev \
    && rm -rf /var/lib/apt/lists/*

# install-toolchain.sh downloads the pinned release and checks its SHA-256.
ARG BLOOD_ARCH=linux-x86_64
COPY toolchain.sh install-toolchain.sh /opt/blood/scripts/
RUN bash /opt/blood/scripts/install-toolchain.sh "$BLOOD_ARCH" --dest /opt/blood \
    && /opt/blood/.toolchain/*/blood --version
