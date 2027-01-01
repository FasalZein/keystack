#!/usr/bin/env bash
# Only scripts/test-linux-vm.sh desktop; never use the invoking user's desktop.
set -euo pipefail
[[ -f /.provisioned && $HOME == /home/runner && -w /run/dbus ]] || exit 2
unset DISPLAY WAYLAND_DISPLAY SWITCHBLADE_HEADLESS SWITCHBLADE_CONTROL_SOCK
export XDG_RUNTIME_DIR=/tmp/runtime
install -d -m 700 "$XDG_RUNTIME_DIR"
probe() { timeout 30 .build/desktop-test --demo "$@"; }
clipboard() {
    echo "File groups under $1"
    touch '/tmp/one file' '/tmp/two%'
    probe write || return 1
    printf 'file:///tmp/one%%20file\r\nfile:///tmp/two%%25\r\n' > /tmp/expected
    if [[ $1 == X11 ]]; then
        timeout 5 xclip -o -selection clipboard -t text/uri-list > /tmp/actual || return 1
    else
        timeout 5 wl-paste -n -t text/uri-list > /tmp/actual || return 1
    fi
    cmp /tmp/expected /tmp/actual || return 1
    probe read
}
if [[ ${1:-} == session ]]; then
    export DISPLAY=:92
    Xvfb "$DISPLAY" -screen 0 1440x900x24 -nolisten tcp &
    timeout 10 bash -c 'until [[ -S /tmp/.X11-unix/X92 ]]; do sleep 0.05; done'
    openbox &
    timeout 10 bash -c 'until wmctrl -m >/dev/null 2>&1; do sleep 0.05; done'
    # BlueZ uses the fixed system socket. /run is a private tmpfs for this run.
    dbus-daemon --session --fork --address=unix:path=/run/dbus/system_bus_socket
    .build/desktop-fixture --demo > /tmp/editor & editor=$!
    timeout 10 bash -c 'until [[ -s /tmp/editor ]]; do sleep 0.05; done'
    rc=0
    probe x11 "$editor" "$(</tmp/editor)" || rc=1
    clipboard X11 || rc=1
    echo "XDND drag out under X11"
    timeout 30 .build/xdnd-test || rc=1
    unset DISPLAY
    printf 'output HEADLESS-1 resolution 1440x900\n' >/tmp/sway.conf
    WLR_BACKENDS=headless WLR_RENDERER=pixman WLR_LIBINPUT_NO_DEVICES=1 sway -c /tmp/sway.conf &
    timeout 10 bash -c 'until compgen -G "$XDG_RUNTIME_DIR/wayland-?" >/dev/null; do sleep 0.05; done'
    sockets=("$XDG_RUNTIME_DIR"/wayland-?)
    export WAYLAND_DISPLAY=${sockets[0]##*/}
    clipboard Wayland || rc=1
    exit "$rc"
fi
mkdir -p .build
lib=libs/ui/.build/linux
bash libs/gui2/linux/build.sh "$lib"
ln -sf "$WGPU_NATIVE_PREFIX/lib/libwgpu_native.a" "$lib/libwgpu_native.a"
flags=(-Wall -Wextra -Werror)
read -ra gtk <<< "$(pkg-config --cflags --libs gtk+-3.0)"
read -ra ui <<< "$(pkg-config --cflags --libs glib-2.0 x11 cairo libpng harfbuzz fontconfig freetype2 wayland-client xkbcommon xcb)"
clang "${flags[@]}" -Ilibs/gui2/linux tests/drag_payload_test.c -o .build/drag-payload-test
clang "${flags[@]}" -Ilibs/gui2/linux tests/xdnd_linux_test.c $(pkg-config --cflags --libs xcb) -o .build/xdnd-test
clang "${flags[@]}" tests/desktop_fixture_linux.c "${gtk[@]}" -o .build/desktop-fixture
clang "${flags[@]}" -Ilibs/gui2/linux tests/desktop_linux.c "$lib"/{libgui2linux,libwgpu_native}.a \
    "${ui[@]}" \
    -lm -ldl -pthread -o .build/desktop-test
rc=0
.build/drag-payload-test || rc=1
timeout 150 dbus-run-session -- bash "$0" session || rc=1
timeout 90 bash tests/tray_linux.sh /tmp/tray || rc=1
exit "$rc"
