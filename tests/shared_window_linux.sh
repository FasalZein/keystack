#!/usr/bin/env bash
# Live two-window test (panel + Standard full window) under Xvfb + openbox and headless sway.
# Needs: clang, wgpu-native, lavapipe, Xvfb, openbox, xdotool, wmctrl, imagemagick, sway, grim,
# wtype, python3. From macOS:
#   SB_LINUX_OUT=<dir> SB_LINUX_IMAGE=<image with those> scripts/linux-container.sh --exec \
#     bash tests/shared_window_linux.sh /out [x11|wayland|all] [asan|tsan]
# asan and tsan rebuild the shell objects with the sanitizer (tsan needs a native host).
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
OUT="${1:-/out}"
WHICH="${2:-all}"
SAN="${3:-}"
mkdir -p "$OUT"
B="$ROOT/.build/shared-window"
mkdir -p "$B"
WGPU_NATIVE_PREFIX="${WGPU_NATIVE_PREFIX:-/usr/local}" bash "$ROOT/libs/gui2/linux/build.sh" "$B/lib" >/dev/null

FLAGS=(-std=c11 -O1 -g -Wall -Wextra -Werror)
if [ "$SAN" = asan ] || [ "$SAN" = tsan ]; then
  if [ "$SAN" = asan ]; then
    FLAGS+=(-fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
  else
    FLAGS+=(-fsanitize=thread -fno-omit-frame-pointer)
  fi
  # Rebuild the shell objects with the sanitizers so the two-window code paths are checked too.
  for f in shell_linux shell_linux_display shell_linux_move shell_linux_window shell_linux_hotkeys_bridge shell_linux_xkb shell_linux_daemon; do
    clang "${FLAGS[@]}" -I"$ROOT/libs/gui2/linux" -I"$ROOT/libs/ui/mac" -I"$ROOT/libs/switchblade_host/mac" -I"$B/lib" \
      $(pkg-config --cflags wayland-client xkbcommon xcb) -c "$ROOT/libs/gui2/linux/$f.c" -o "$B/lib/$f.o"
  done
  ar rcs "$B/lib/libgui2linux.a" "$B"/lib/shell_linux*.o
  # Leaks are off: wgpu-native and fontconfig keep process-lifetime allocations.
  export ASAN_OPTIONS=detect_leaks=0:abort_on_error=1 UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1
  # lavapipe (Mesa's software Vulkan) is not instrumented; its worker threads race by TSan's view.
  # TSan keeps going (exitcode 0): libxcb and libwayland-client are not instrumented and report
  # lock-order noise from their own connect paths. Read every report's frames in the log.
  printf 'race:libvulkan_lvp.so\nrace:libLLVM\n' > /tmp/tsan-sw.supp
  export TSAN_OPTIONS="halt_on_error=0:exitcode=0:second_deadlock_stack=1:suppressions=/tmp/tsan-sw.supp:external_symbolizer_path=$(command -v llvm-symbolizer-18 || command -v llvm-symbolizer || ls /usr/lib/llvm-18/bin/llvm-symbolizer)"
fi
clang "${FLAGS[@]}" -I"$ROOT/libs/gui2/linux" -I"$ROOT/libs/ui/mac" -I"$ROOT/libs/switchblade_host/mac" -I"$B/lib" \
  $(pkg-config --cflags wayland-client xkbcommon xcb) \
  "$ROOT/tests/shared_window_linux_test.c" "$B/lib/libgui2linux.a" /usr/local/lib/libwgpu_native.a \
  $(pkg-config --libs freetype2 harfbuzz fontconfig libpng cairo wayland-client xkbcommon xcb) \
  -ldl -lpthread -lm -o "$B/shared_window_linux_test"

export XDG_RUNTIME_DIR=/tmp/xdg-sw
rm -rf "$XDG_RUNTIME_DIR"; mkdir -m 0700 -p "$XDG_RUNTIME_DIR"
unset SWITCHBLADE_CONTROL_SOCK SWITCHBLADE_HEADLESS
rc=0

if [ "$WHICH" = all ] || [ "$WHICH" = x11 ]; then
  Xvfb :91 -screen 0 1600x1000x24 >/tmp/xvfb.log 2>&1 &
  XPID=$!
  for _ in $(seq 50); do [ -e /tmp/.X11-unix/X91 ] && break; sleep 0.1; done
  DISPLAY=:91 openbox >/tmp/openbox.log 2>&1 &
  OPID=$!
  for _ in $(seq 50); do DISPLAY=:91 wmctrl -m >/dev/null 2>&1 && break; sleep 0.1; done
  ( unset WAYLAND_DISPLAY; DISPLAY=:91 "$B/shared_window_linux_test" --x11 --out "$OUT" ) 2>&1 | tee "$OUT/x11${SAN:+-$SAN}.log" || rc=1
  kill "$OPID" "$XPID" 2>/dev/null || true
  wait "$OPID" "$XPID" 2>/dev/null || true
fi

if [ "$WHICH" = all ] || [ "$WHICH" = wayland ]; then
  rm -f "$XDG_RUNTIME_DIR"/keystack.sock
  printf 'output HEADLESS-1 resolution 1600x1000\ndefault_border normal\nexec_always true\n' > /tmp/sway-sw.conf
  # Headless sway has no desktop portal. Use a compositor hotkey bound to the
  # launcher's toggle socket, as on a Wayland session without GlobalShortcuts.
  # KS_SWAY_DEFAULT=1 also exercises the default urgent-only policy.
  if [ -z "${KS_SWAY_DEFAULT:-}" ]; then echo 'focus_on_window_activation focus' >>/tmp/sway-sw.conf; fi
  printf 'bindsym F8 exec "%s/shared_window_linux_test" --toggle\n' "$B" >>/tmp/sway-sw.conf
  WLR_BACKENDS=headless WLR_RENDERER=pixman WLR_LIBINPUT_NO_DEVICES=1 sway -c /tmp/sway-sw.conf >/tmp/sway.log 2>&1 &
  SPID=$!
  for _ in $(seq 100); do ls "$XDG_RUNTIME_DIR"/wayland-* >/dev/null 2>&1 && break; sleep 0.1; done
  WL="$(basename "$(ls "$XDG_RUNTIME_DIR"/wayland-? | head -1)")"
  export SWAYSOCK="$(ls "$XDG_RUNTIME_DIR"/sway-ipc.* | head -1)"
  # Headless sway has no keyboard: hold one virtual keyboard open so the seat keeps its
  # keyboard capability between the short wtype calls of the test.
  WAYLAND_DISPLAY="$WL" wtype -s 3600000 -k Shift_L &
  KPID=$!
  sleep 0.3
  ( unset DISPLAY; WAYLAND_DISPLAY="$WL" "$B/shared_window_linux_test" --wayland --out "$OUT" ) 2>&1 | tee "$OUT/wayland${SAN:+-$SAN}.log" || rc=1
  kill "$KPID" "$SPID" 2>/dev/null || true
  wait "$KPID" "$SPID" 2>/dev/null || true
fi
exit "$rc"
