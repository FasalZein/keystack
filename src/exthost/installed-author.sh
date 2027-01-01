#!/usr/bin/env bash
# Only this harness has a shell. Each app invocation receives an empty PATH
# and an isolated profile, from outside the source tree.
set -euo pipefail
ks=${1:?absolute path to installed executable}
[[ $ks == /* ]]
work=$(mktemp -d)
pid=
cleanup() {
    if [[ -n $pid ]]; then kill -TERM "$pid" 2>/dev/null || :; wait "$pid" || :; fi
    rm -rf "$work"
}
trap cleanup EXIT
await_log() {
    local end=$((SECONDS + 20))
    until grep -q "$1" "$work/dev.log"; do
        if (( SECONDS >= end )) || ! kill -0 "$pid"; then tail -20 "$work/dev.log"; return 1; fi
        sleep .05
    done
}
cd "$work"
mkdir home profile projects
app() { env -i PATH= HOME="$work/home" SWITCHBLADE_HOME="$work/profile" "$ks" ext "$@"; }
for kind in manifest typescript; do
    slug=demo-$kind
    src=$work/projects/$slug
    if [[ $kind == typescript ]]; then
        app create "$slug" --dir "$work/projects"
        if app create demo-blood --template blood --dir "$work/projects"; then exit 1; fi
        test ! -e "$work/projects/demo-blood"
    else
        app create "$slug" --template "$kind" --dir "$work/projects"
    fi
    app test "$src" --json
    app install "$src" --yes
    dest=$work/profile/config/extensions/$slug/switchblade.toml
    cp "$dest" first
    printf '\n# edited\n' >> "$src/switchblade.toml"
    app update "$slug" --yes
    grep -q '^# edited' "$dest"
    app rollback "$slug" --yes
    cmp first "$dest"
    if [[ $kind == typescript ]]; then
        # Run the live authoring loop with only the installed worker. A unique
        # socket keeps this harness away from any existing launcher session.
        env -i PATH= HOME="$work/home" SWITCHBLADE_HOME="$work/profile" SWITCHBLADE_CONTROL_SOCK="$work/unused.sock" "$ks" ext dev "$src" >"$work/dev.log" 2>&1 & pid=$!
        await_log 'Installed demo-typescript'
        cp "$dest" "$work/good"
        test -s "$src/keystack.d.ts"
        printf '\nfunction {\n' >> "$src/main.ts"
        await_log 'Not published'
        if app test "$src" --json; then exit 1; fi
        cmp "$dest" "$work/good"
        kill -TERM "$pid"; wait "$pid"; pid=
    fi
    if [[ $kind == manifest ]]; then mv "$dest" "$(dirname "$dest")/manifest.toml"; fi
    app remove "$slug"
    test ! -e "$(dirname "$dest")"
done
app create demo-row --part app.row.actions --dir "$work/projects"
app test "$work/projects/demo-row" --json
app discover field | grep copy-field
app install catalog:copy-field --yes > "$work/verified-offer"
grep -q "^Bundled sample" "$work/verified-offer"
test -s "$work/profile/config/extensions/copy-field/switchblade.toml"
app icon copy-field book purple
app icon copy-field/copy arrow.clockwise teal
grep -q 'arrow.clockwise' "$work/profile/share/extension-icons.json"
app icon copy-field/copy reset
if grep -q 'arrow.clockwise' "$work/profile/share/extension-icons.json"; then exit 1; fi
app remove copy-field --purge
if grep -q 'copy-field' "$work/profile/share/extension-icons.json"; then exit 1; fi
# Optional offscreen proof, using the same isolated profile and --demo data.
if [[ -n ${2:-} ]]; then
    HOME="$work/home" SWITCHBLADE_HOME="$work/profile" "$ks" --demo --headless-mode settings --settings-tab extensions --headless-query discover --headless-render "$2/settings-discover.png"
    for mode in develop-test develop-discover develop-discover-review develop-discover-{installed,updated,restored,removed}; do
        HOME="$work/home" SWITCHBLADE_HOME="$work/profile" "$ks" --demo --headless-mode "$mode" --headless-render "$2/$mode.png"
        test -s "$2/$mode.png"
    done
fi
echo 'PASS installed starters, rollback and verified offline catalog with empty PATH'
