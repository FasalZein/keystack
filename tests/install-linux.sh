#!/bin/sh
# Runs scripts/install-linux.sh on made-up homes (KEYSTACK_OS=Linux, any machine): the Exec line for a home with
# each sign that the Desktop Entry rules quote, no write through a link, and --remove that takes only its own files.
# The Exec lines expected here are the ones src/settings/panes_linux_tests.blood parses back.
set -eu
cd "$(dirname "$0")/.."
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
fail=0
bad() { echo "FAIL: $*"; fail=1; }
mkdir "$T/rel"
printf 'appimage bytes\n' > "$T/rel/keystack-9.9.9-linux-x64.AppImage"
if command -v sha256sum > /dev/null 2>&1; then s=$(sha256sum "$T/rel/keystack-9.9.9-linux-x64.AppImage" | cut -c1-64)
else s=$(shasum -a 256 "$T/rel/keystack-9.9.9-linux-x64.AppImage" | cut -c1-64); fi
printf '%s  keystack-9.9.9-linux-x64.AppImage\n' "$s" > "$T/rel/SHA256SUMS"
run() { # HOME ARGS...
    h=$1; shift
    env -i PATH="$PATH" HOME="$h" KEYSTACK_OS=Linux KEYSTACK_MACHINE=x86_64 KEYSTACK_FILES="$T/rel" sh scripts/install-linux.sh "$@"
}
i=0
while IFS='|' read -r sign want; do
    i=$((i + 1))
    h="$T/h$i/home $sign"
    mkdir -p "$h"
    run "$h" > /dev/null || { bad "install with $sign"; continue; }
    got=$(sed -n 's/^Exec=//p' "$h/.local/share/applications/keystack.desktop")
    exp=$(printf '%s' "$want" | sed "s#HOME#$T/h$i/home#")
    [ "$got" = "$exp" ] || bad "Exec for $sign: $got (want $exp)"
    [ -x "$h/.local/bin/keystack" ] || bad "no program for $sign"
done << 'EOF'
x|"HOME x/.local/bin/keystack" --background
%u|"HOME %%u/.local/bin/keystack" --background
"|"HOME \\"/.local/bin/keystack" --background
$|"HOME \\$/.local/bin/keystack" --background
`|"HOME \\`/.local/bin/keystack" --background
\|"HOME \\\\/.local/bin/keystack" --background
EOF
# A link left at any name in the target folders is never written through.
h="$T/link"; mkdir -p "$h/.local/bin" "$h/.local/share/applications"
echo notes > "$T/notes.txt"
for n in keystack.new .keystack.AAAAAA; do ln -s "$T/notes.txt" "$h/.local/bin/$n"; ln -s "$T/notes.txt" "$h/.local/share/applications/$n"; done
run "$h" > /dev/null || bad "install beside links"
[ "$(cat "$T/notes.txt")" = notes ] || bad "wrote through a link"
[ -f "$h/.local/bin/keystack" ] && [ ! -L "$h/.local/bin/keystack" ] || bad "program is not a plain file"
ls -a "$h/.local/bin" | grep -q '^\.keystack\.[^A]' && bad "temporary file left"
# --remove: its own files go; a person's own program and entry stay and are named.
out=$(run "$h" --remove)
[ ! -e "$h/.local/bin/keystack" ] && [ ! -e "$h/.local/share/applications/keystack.desktop" ] || bad "remove left own files"
h="$T/own"; mkdir -p "$h/.local/bin" "$h/.local/share/applications"
echo '#!/bin/sh' > "$h/.local/bin/keystack"; printf '[Desktop Entry]\nName=Mine\n' > "$h/.local/share/applications/keystack.desktop"
out=$(run "$h" --remove)
[ -f "$h/.local/bin/keystack" ] && [ -f "$h/.local/share/applications/keystack.desktop" ] || bad "remove took files it did not install"
case $out in *"Left alone"*keystack*) ;; *) bad "remove did not name what it left: $out" ;; esac
# Installed, then the program replaced by the person: the entry goes, the program stays.
run "$h/x" > /dev/null 2>&1 || true
h2="$T/swap"; mkdir -p "$h2"; run "$h2" > /dev/null; echo mine > "$h2/.local/bin/keystack"
out=$(run "$h2" --remove)
[ -f "$h2/.local/bin/keystack" ] && [ ! -e "$h2/.local/share/applications/keystack.desktop" ] || bad "remove after swap"
# A relative XDG_BIN_HOME is ignored.
h="$T/rel-home"; mkdir -p "$h"
(cd "$T" && env -i PATH="$PATH" HOME="$h" XDG_BIN_HOME=relbin KEYSTACK_OS=Linux KEYSTACK_MACHINE=x86_64 KEYSTACK_FILES="$T/rel" sh "$OLDPWD/scripts/install-linux.sh" > /dev/null) || bad "install with relative XDG_BIN_HOME"
[ -x "$h/.local/bin/keystack" ] && [ ! -e "$T/relbin" ] || bad "relative XDG_BIN_HOME used"
[ $fail = 0 ] && echo "install-linux: all pass"
exit $fail
