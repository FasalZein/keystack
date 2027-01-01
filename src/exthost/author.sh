#!/usr/bin/env bash
# Exercise the installed CLI without reading the developer's profile or starting a window.
set -euo pipefail
cd "$(dirname "$0")/../.."
ks=${1:-$PWD/.build/switchblade}
dir=$(mktemp -d)
pid=
cleanup() {
    if [[ -n $pid ]]; then kill -TERM "$pid" 2>/dev/null || :; wait "$pid" || :; fi
    rm -rf "$dir"
}
trap cleanup EXIT
export HOME="$dir" SWITCHBLADE_HOME="$dir/profile" KEYSTACK_SDK="$PWD" XDG_CONFIG_HOME="$dir/config" XDG_CACHE_HOME="$dir/cache"
mkdir "$dir/source" "$SWITCHBLADE_HOME"
src="$dir/source/demo-notes"
dest="$SWITCHBLADE_HOME/config/extensions/demo-notes"
manifest="$dest/switchblade.toml"
review() { "$ks" ext approvals | awk '$1 == "review" { print $2 }'; }
wait_for() {
    local end=$((SECONDS + 30))
    until "$@"; do
        if (( SECONDS >= end )) || ! kill -0 "$pid"; then tail -30 "$dir/dev.log"; return 1; fi
        sleep .05
    done
}
"$ks" ext create demo-notes --template typescript --dir "$dir/source"
"$ks" ext test "$src" --json
"$ks" ext install "$src" --yes
first=$(review)
[[ ${#first} == 64 ]]
"$ks" ext approve demo-notes --digest "$first"
"$ks" ext approvals --json | grep '"approved":true'
printf '\n// revised\n' >> "$src/main.ts"
"$ks" ext update demo-notes --yes
if "$ks" ext approve demo-notes --digest "$first"; then exit 1; fi
"$ks" ext approvals --json | grep '"approved":false'
"$ks" ext dev "$src" >"$dir/dev.log" 2>&1 & pid=$!
wait_for grep -q 'Installed demo-notes' "$dir/dev.log"
cp "$manifest" "$dir/good"
cp "$src/main.ts" "$dir/working"
printf '\nconst problem: string = 42;\n' >> "$src/main.ts"
wait_for grep -q 'Not published' "$dir/dev.log"
if "$ks" ext test "$src" --json; then exit 1; fi
cmp "$manifest" "$dir/good"
echo 'PASS broken edit did not publish'
{ head -c 65536 "$dir/working"; printf '\n// repaired\n'; } > "$src/main.ts"
changed() { ! cmp -s "$manifest" "$dir/good"; }
wait_for changed
kill -TERM "$pid"; wait "$pid"; pid=
"$ks" ext test "$src" --json
"$ks" ext approve demo-notes --digest "$(review)"
"$ks" ext revoke demo-notes
"$ks" ext remove demo-notes --purge
[[ ! -e $dest ]]
echo 'PASS created, tested, installed, approved, updated, edited, failed, repaired, reapproved and removed'
