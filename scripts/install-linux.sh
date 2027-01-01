#!/bin/sh
# Install Keystack for this user on Linux x86_64 from a release folder, or remove it again:
#
#     KEYSTACK_FILES=/path/to/release scripts/install-linux.sh
#     scripts/install-linux.sh --remove
#
# The folder holds keystack-<version>-linux-x64.AppImage and the release's SHA256SUMS. The AppImage is
# checked against SHA256SUMS before anything is copied; a missing or wrong sum installs nothing. Files go
# to ~/.local/bin/keystack and ~/.local/share/applications/keystack.desktop; no root, no download.
# --remove takes away only files this script wrote: the desktop entry carries a marker and the sum of the
# program it installed. Anything else at those paths stays and is named.
set -eu

stop() { echo "install-linux.sh: $*" >&2; exit 1; }
has() { command -v "$1" > /dev/null 2>&1; }

# XDG: a relative value is ignored.
BIN_DIR=${XDG_BIN_HOME:-}
case $BIN_DIR in /*) ;; *) BIN_DIR=$HOME/.local/bin ;; esac
DATA_DIR=${XDG_DATA_HOME:-}
case $DATA_DIR in /*) ;; *) DATA_DIR=$HOME/.local/share ;; esac
APP_DIR=$DATA_DIR/applications
MARK=X-Keystack-Installer=install-linux.sh
BIN=$BIN_DIR/keystack
DESKTOP=$APP_DIR/keystack.desktop

sum_of() { # FILE: its SHA-256 in hex
    if has sha256sum; then sha256sum "$1" | cut -c1-64
    elif has shasum; then shasum -a 256 "$1" | cut -c1-64
    else stop "This needs sha256sum (coreutils) to check the download."; fi
}

exec_arg() { # VALUE: one quoted Exec argument by the Desktop Entry rules (quote, then string escapes)
    printf '"%s"' "$(printf '%s' "$1" | sed -e 's/[\\"`$]/\\&/g' -e 's/%/%%/g' -e 's/\\/\\\\/g')"
}

mine() { # FILE: a plain file (not a link) this script wrote
    [ -f "$1" ] && [ ! -L "$1" ]
}

remove() {
    kept=
    if mine "$DESKTOP" && grep -qx "$MARK" "$DESKTOP"; then
        sum=$(sed -n 's/^X-Keystack-Sha256=//p' "$DESKTOP" | head -n 1)
        if mine "$BIN" && [ -n "$sum" ] && [ "$(sum_of "$BIN")" = "$sum" ]; then rm -f "$BIN"
        elif [ -e "$BIN" ] || [ -L "$BIN" ]; then kept="$kept $BIN"; fi
        rm -f "$DESKTOP"
    else
        for f in "$BIN" "$DESKTOP"; do if [ -e "$f" ] || [ -L "$f" ]; then kept="$kept $f"; fi; done
    fi
    if [ -n "$kept" ]; then echo "Left alone, not installed by this script:$kept"; fi
    echo "Keystack is removed. Your settings and clipboard history stay in ~/.config and ~/.local/share."
}

install_from() { # FOLDER
    files=$1
    [ -d "$files" ] || stop "No release folder at $files"
    [ -f "$files/SHA256SUMS" ] || stop "$files has no SHA256SUMS, so the file cannot be checked."
    app=
    for f in "$files"/keystack-*-linux-x64.AppImage; do
        [ -f "$f" ] || continue
        [ -z "$app" ] || stop "$files holds more than one Keystack AppImage; keep one."
        app=$f
    done
    [ -n "$app" ] || stop "$files has no keystack-<version>-linux-x64.AppImage"
    name=${app##*/}
    want=$(awk -v n="$name" '{ f = $2; sub(/^\*/, "", f) } f == n { print $1; exit }' "$files/SHA256SUMS")
    [ -n "$want" ] || stop "SHA256SUMS does not list $name"
    got=$(sum_of "$app")
    [ "$got" = "$want" ] || stop "$name does not match SHA256SUMS; nothing was installed."
    case $BIN in *"
"*) stop "The install path holds a line break; choose another XDG_BIN_HOME." ;; esac
    mkdir -p "$BIN_DIR" "$APP_DIR"
    # Fresh files beside the targets (mktemp never opens through a link), then renamed into place,
    # so a running copy never sees half a file.
    tmp_bin=$(mktemp "$BIN_DIR/.keystack.XXXXXX")
    tmp_desk=
    trap 'rm -f "$tmp_bin" ${tmp_desk:+"$tmp_desk"}' EXIT
    cp "$app" "$tmp_bin"
    chmod 755 "$tmp_bin"
    [ "$(sum_of "$tmp_bin")" = "$want" ] || stop "The copy of $name changed on the way; nothing was installed."
    tmp_desk=$(mktemp "$APP_DIR/.keystack.XXXXXX")
    cat > "$tmp_desk" << EOF
[Desktop Entry]
Type=Application
Name=Keystack
Comment=Launcher for apps, files, clipboard and commands
Exec=$(exec_arg "$BIN") --background
Icon=keystack
Terminal=false
Categories=Utility;
StartupWMClass=keystack
$MARK
X-Keystack-Sha256=$want
EOF
    chmod 644 "$tmp_desk"
    mv -f "$tmp_bin" "$BIN"
    mv -f "$tmp_desk" "$DESKTOP"
    trap - EXIT
    echo "Keystack is installed as $BIN. Start it from your apps, or run: keystack --background"
    case ":$PATH:" in *":$BIN_DIR:"*) ;; *) echo "Add $BIN_DIR to PATH to run keystack by name." ;; esac
}

main() {
    [ "${KEYSTACK_OS:-$(uname -s)}" = Linux ] || stop "This is for Linux."
    case ${KEYSTACK_MACHINE:-$(uname -m)} in
        x86_64|amd64) ;;
        *) stop "There is no Keystack for $(uname -m) yet, only for x86_64." ;;
    esac
    case ${1:-} in
        --remove) remove ;;
        "") [ -n "${KEYSTACK_FILES:-}" ] || stop "Set KEYSTACK_FILES to the release folder."; install_from "$KEYSTACK_FILES" ;;
        *) stop "Use: KEYSTACK_FILES=FOLDER $0, or $0 --remove" ;;
    esac
}

main "$@"
