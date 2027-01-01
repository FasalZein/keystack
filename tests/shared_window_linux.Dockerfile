# Image for tests/shared_window_linux.sh: the scripts/linux-container.sh image plus X11, a
# window manager, headless sway and input/screenshot tools.
#   docker build --platform linux/arm64 --build-arg BASE=<linux-container.sh image> \
#     -t keystack-linux-window:arm64 -f tests/shared_window_linux.Dockerfile tests
#   SB_LINUX_IMAGE=keystack-linux-window:arm64 SB_LINUX_OUT=<dir> scripts/linux-container.sh \
#     --exec bash tests/shared_window_linux.sh /out [x11|wayland|all] [asan|tsan]
ARG BASE
FROM $BASE
ARG DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends \
      xvfb xdotool x11-utils x11-apps imagemagick sway grim wtype procps xwayland openbox wmctrl \
      xclip wl-clipboard libxtst-dev x11-xkb-utils \
    && rm -rf /var/lib/apt/lists/*
