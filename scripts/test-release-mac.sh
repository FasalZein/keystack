#!/usr/bin/env bash
# scripts/release-mac.sh with stand-ins for the build, the tests and GitHub: refusals, cut-off starts, publish and undo.
# Real are the script, git, the lock and the folders. Seconds, no compiler, no network.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
. "$ROOT/scripts/lib/release-version.sh"
T="$(mktemp -d "${PI_SCRATCH:-${TMPDIR:-/tmp}}/release.XXXXXX")"
T="$(cd "$T" && pwd -P)"
trap 'rm -rf "$T"' EXIT
trap 'echo "test-release-mac.sh failed at line $LINENO" >&2; tail -20 "$T/out" >&2 || :' ERR
fail() { echo "FAILED: $*" >&2; tail -20 "$T/out" >&2; exit 1; }

# 1. Order of versions: every pair of a list that is written in order.
order=(0.0.1-alpha1 0.0.1 0.1.0-alpha1 0.1.0-alpha2 0.1.0-alpha10 0.1.0-beta1 0.1.0-rc1 0.1.0-rc2 0.1.0 0.1.1-alpha1 0.1.1 0.2.0 0.10.0 1.0.0 10.0.0)
for ((i = 0; i < ${#order[@]}; i++)); do
  for ((j = 0; j < ${#order[@]}; j++)); do
    said=no; if release_newer "${order[i]}" "${order[j]}"; then said=yes; fi
    want=no; if [ "$i" -gt "$j" ]; then want=yes; fi
    [ "$said" = "$want" ] || fail "${order[i]} larger than ${order[j]}: $said"
  done
done
[ "$(printf '%s\n' 0.1.0-alpha2 junk 0.1.0-alpha10 v9.0.0 .work | release_highest)" = 0.1.0-alpha10 ] || fail highest
for bad in '' 1 1.2 v1.2.3 1.2.3-alpha 1.2.3-alpha0 01.2.3 1.2.3-gamma1 '1.2.3 ' ../1.2.3 1.2.3-alpha1/x; do
  if release_key "$bad" > /dev/null; then fail "took '$bad' for a version"; fi
done

# 2. A small repository with the real script and stand-ins around it.
R="$T/repo"
mkdir -p "$R/scripts/lib" "$R/docs/releases" "$T/bin" "$T/tools/0.0.1" "$T/hub"
cp "$ROOT/scripts/release-mac.sh" "$R/scripts/"
cp "$ROOT/scripts/lib/release-version.sh" "$R/scripts/lib/"
echo compiler > "$T/tools/0.0.1/blood"
cat > "$R/scripts/toolchain.sh" <<EOF
BLOOD=$T/tools/0.0.1/blood BLOOD_TAG=0.0.1 BLOOD_COMMIT=abc BLOOD_MACOS_SHA256=$(shasum -a 256 < "$T/tools/0.0.1/blood" | cut -c1-64)
_sb_sha256_matches() { [ "\$(shasum -a 256 < "\$1" | cut -c1-64)" = "\$2" ]; }
EOF
cat > "$R/scripts/test.sh" <<EOF
#!/bin/bash
[ "\$*" = --proved ] || { echo "a whole run was started" >> $T/whole; exit 9; }
[ -e $T/proved ] || { echo "no record"; exit 1; }
[ ! -e $T/commits-meanwhile ] || { rm $T/commits-meanwhile; git -C $T/repo -c user.name=demo -c user.email=demo@example.invalid commit -q --allow-empty -m meanwhile; }
echo "6401 tests, green on \$(git rev-parse HEAD), records in \$SWITCHBLADE_PROOFS"
EOF
cat > "$R/scripts/build.sh" <<EOF
#!/bin/bash
echo "\$* \$PWD" >> $T/builds
if [ -e $T/build-waits ]; then touch $T/build-started; while [ -e $T/build-waits ]; do sleep .05; done; fi
if [ -e $T/build-edits ]; then echo x >> VERSION; fi
if [ -e $T/build-breaks ]; then echo "the build broke"; exit 1; fi
mkdir -p .build; cat VERSION > .build/app
EOF
cat > "$R/scripts/test-live.sh" <<'EOF'
#!/bin/bash
test -s .build/app
EOF
cat > "$R/scripts/package-mac.sh" <<'EOF'
#!/bin/bash
set -e
if [ "$1" = --check ]; then test -s "$2"; exit; fi
zip="Keystack-$(cat VERSION)-macos-arm64.zip"
git rev-parse HEAD > "$1/$zip"
cd "$1"; shasum -a 256 "$zip" > "$zip.sha256"; echo "read me" > ALPHA.md
EOF
cat > "$R/scripts/test-packed-mac.sh" <<'EOF'
#!/bin/bash
test -s "$1"
EOF
chmod +x "$R"/scripts/*.sh
printf '.build/\n.toolchain/\n' > "$R/.gitignore"
g() { git -C "$R" -c user.name=demo -c user.email=demo@example.invalid "$@"; }
version() { echo "$1" > "$R/VERSION"; printf -- '---\ndate: 2027-01-01\n---\n\nWhat is new in %s\n\n---\nmore\n' "$1" > "$R/docs/releases/$1.md"; g add -A; g commit -qm "$1"; }
pushed() { g update-ref refs/remotes/keystack/main HEAD; }
g init -q; version 0.1.0-alpha1; pushed

# GitHub: releases in one JSON file, tags with their commit in another, files in a folder by number.
# $H/before, when there, runs before each call with its words: what somebody else does meanwhile.
cat > "$T/bin/gh" <<EOF
#!/bin/bash
set -euo pipefail
H=$T/hub
EOF
cat >> "$T/bin/gh" <<'EOF'
echo "$*" >> "$H/calls"
[ ! -e "$H/before" ] || . "$H/before"
if [ -e "$H/fail-at" ] && [[ "$*" == *$(cat "$H/fail-at")* ]]; then echo "no network" >&2; exit 1; fi
change() { jq "$@" < "$H/releases" > "$H/new"; mv "$H/new" "$H/releases"; }
[ "$1" = api ]; shift
verb=GET path= input=
while [ $# -gt 0 ]; do case "$1" in -X) verb=$2; shift 2 ;; -H | -F) shift 2 ;; --input) input=$2; shift 2 ;; --paginate) shift ;; *) path=$1; shift ;; esac; done
id=${path##*/releases/}; id=${id%%/*}
case "$verb $path" in
  "GET "*/releases\?*) cat "$H/releases" ;;
  "POST https://uploads.github.com/"*) name=${path##*name=}; aid=$((1000 + $(ls "$H/files" | wc -l)))
    cp "$input" "$H/files/$aid"; [ ! -e "$H/spoils" ] || echo spoiled >> "$H/files/$aid"
    change --argjson id "$id" --argjson aid $aid --arg n "$name" 'map(if .id == $id then .assets += [{id: $aid, name: $n, download_count: 2}] else . end)'; echo '{}' ;;
  "POST "*/releases) cat > "$H/body"
    change --slurpfile b "$H/body" '. + [$b[0] + {id: ((map(.id) | max // 6) + 1), assets: []}]'; jq '.[-1]' "$H/releases" ;;
  "PATCH "*) jq -r --argjson id "$id" '.[] | select(.id == $id) | .tag_name + " " + .target_commitish' "$H/releases" >> "$H/tags"
    change --argjson id "$id" 'map(if .id == $id then .draft = false else . end)'; echo '{}' ;;
  "DELETE "*/releases/*) change --argjson id "$id" 'map(select(.id != $id))' ;;
  "DELETE "*/git/refs/tags/*) grep -v "^${path##*/} " "$H/tags" > "$H/new" || :; mv "$H/new" "$H/tags" ;;
  "GET "*/releases/assets/*) cat "$H/files/${path##*/}" ;;
  "GET "*/releases/*) jq --argjson id "$id" '.[] | select(.id == $id)' "$H/releases" ;;
  "GET "*/matching-refs/*) jq -Rn '[inputs | split(" ") | {ref: ("refs/tags/" + .[0]), object: {sha: .[1]}}]' < "$H/tags" ;;
  "GET "*/commits/HEAD) echo '{"sha":"0123456789abcdef-their-head"}' ;;
  "GET "*/commits/*) [ -e "$H/has-commit" ] || { echo "gh: No commit found (HTTP 422)" >&2; exit 1; }; echo '{}' ;;
  "GET repos/"*) jq -n --argjson p "$(cat "$H/private")" '{private: $p}' ;;
  *) echo "gh stand-in does not know: $verb $path" >&2; exit 64 ;;
esac
EOF
cat > "$T/bin/curl" <<EOF
#!/bin/bash
for url; do :; done
cat "$T/hub/files/\$(jq -r --arg n "\${url##*/}" '[.[] | select(.draft | not) | .assets[] | select(.name == \$n)][0].id' "$T/hub/releases")"
EOF
chmod +x "$T/bin/gh" "$T/bin/curl"
mkdir -p "$T/hub/files"; echo '[]' > "$T/hub/releases"; : > "$T/hub/tags"; : > "$T/hub/calls"; echo false > "$T/hub/private"; : > "$T/builds"
export PATH="$T/bin:$PATH" KEYSTACK_RELEASES="$T/releases"
release() { "$R/scripts/release-mac.sh" "$@" > "$T/out" 2>&1; }
refuses() { # WORDS ARGS...: fails and says WORDS
  local words=$1
  shift
  if release "$@"; then fail "took: $* (wanted: $words)"; fi
  grep -qF -- "$words" "$T/out" || fail "no '$words' for: $*"
}
says() { grep -qF -- "$1" "$T/out" || fail "did not say '$1'"; }
V=0.1.0-alpha1 D="$T/releases/0.1.0-alpha1" Z=Keystack-0.1.0-alpha1-macos-arm64.zip

# 3. Refusals: each with its reason, and before anything is built.
refuses "no green whole run. Make one with: ./scripts/test.sh" $V
touch "$T/proved"
refuses "is no version" v0.1.0
refuses "VERSION says 0.1.0-alpha1, not 0.1.0-alpha2" 0.1.0-alpha2
touch "$R/stray"; refuses "not committed" $V; rm "$R/stray"
g rm -q docs/releases/$V.md; g commit -qm "no notes"
refuses "is not on keystack main" $V
pushed; refuses "missing release notes" $V
mkdir -p "$R/docs/releases"; echo ' ' > "$R/docs/releases/$V.md"; g add -A; g commit -qm "empty notes"; pushed; refuses "missing release notes" $V
version $V; pushed
g tag keystack-v0.1.0-alpha2; refuses "not larger than the last one, 0.1.0-alpha2" $V; g tag -d keystack-v0.1.0-alpha2 > /dev/null
echo other >> "$T/tools/0.0.1/blood"; refuses "not the pinned compiler" $V; echo compiler > "$T/tools/0.0.1/blood"
refuses "no finished release" $V --publish demo/public
[ ! -s "$T/builds" ] && [ ! -e "$T/whole" ] && [ ! -s "$T/hub/calls" ] || fail "something ran before a refusal"

# 4. Starts that end early leave no folder, and the next one begins clean.
touch "$T/build-breaks"; refuses "the build broke" $V; rm "$T/build-breaks"
touch "$T/build-edits"; refuses "the build changed the sources" $V; rm "$T/build-edits"
[ ! -e "$D" ] || fail "a failed start left a release"
touch "$T/build-waits"
"$R/scripts/release-mac.sh" $V > "$T/out-cut" 2>&1 &
cut=$!
until [ -e "$T/build-started" ]; do sleep .05; done
kill -9 $cut; wait $cut 2>/dev/null || :
echo old > "$T/releases/.work/release/left-over"
refuses "another release is being made" $V # the build of the killed start still runs
rm "$T/build-waits"
for _ in {1..100}; do release $V && break; grep -qF "another release" "$T/out" || fail "after a cut"; sleep .05; done
[ "$(cd "$D" && echo *)" = "ALPHA.md $Z $Z.sha256 NOTES.md release.json" ] || fail "the folder holds $(ls "$D")"
[ ! -e "$T/releases/.work" ] || fail ".work stayed"
jq -e --arg c "$(g rev-parse HEAD)" '.commit == $c and (.whole_run | startswith("6401 tests, green on " + $c)) and (.whole_run | endswith("/.git/test-proofs")) and (.seconds | keys | length == 6)' "$D/release.json" > /dev/null || fail record
[ "$(head -1 "$D/NOTES.md")" = "What is new in $V" ] && grep -qx -- --- "$D/NOTES.md" || fail "the head of the notes: $(cat "$D/NOTES.md")"
n=$(wc -l < "$T/builds"); release $V; says "already made"; [ "$(wc -l < "$T/builds")" = "$n" ] || fail "built twice"
echo more > "$R/more"; g add -A; g commit -qm more; pushed; refuses "already made from commit" $V

# 5. Publish: only the tested bytes, and nothing public before they were downloaded and compared.
H="$T/hub" P="--publish demo/public"
drafts() { jq -r 'map(.draft) | @csv' "$H/releases"; }
clean() { echo '[]' > "$H/releases"; : > "$H/tags"; rm -f "$H/before" "$H/fail-at" "$H/spoils"; }
unseen() { [[ "$(drafts)" != *false* ]] || fail "$1 became public"; [ ! -s "$H/tags" ] || fail "$1 left a tag"; }
theirs() { jq -n --arg t "$1" --argjson d "$2" '[{id: 1, tag_name: $t, draft: $d, target_commitish: "x", assets: []}]' > "$H/releases"; }
echo true > "$H/private"; refuses "is private" $V $P
echo false > "$H/private"; refuses "is public" $V --publish-private demo/public
echo null > "$H/private"; for how in --publish --publish-private; do refuses "did not say whether" $V $how demo/public; done; echo false > "$H/private"
cp "$D/$Z" "$T/kept"; echo x >> "$D/$Z"; refuses "not the file that was tested" $V $P; cp "$T/kept" "$D/$Z"
cp "$D/NOTES.md" "$T/kept"; echo x >> "$D/NOTES.md"; refuses "NOTES.md was changed" $V $P; cp "$T/kept" "$D/NOTES.md"
echo "keystack-v$V abc" > "$H/tags"; refuses "without a release" $V $P; clean
theirs keystack-v0.1.0-alpha3 false; refuses "already has 0.1.0-alpha3" $V $P; clean
theirs keystack-v$V true; refuses "Somebody made it" $V $P; [ "$(drafts)" = true ] || fail "the draft of somebody else is gone"
refuses "was not made from this folder" $V --undo demo/public; [ "$(drafts)" = true ] || fail "undo took the draft of somebody else"; clean
theirs keystack-v$V false; refuses "was not made from this folder" $V $P; clean
touch "$H/spoils"; refuses "not the tested file" $V $P; unseen "a spoiled upload"; rm "$H/spoils"
# A question that gets no answer is not a "no", at every step before the last.
for at in "--paginate" "matching-refs" "commits/" "-X POST repos" "uploads" "releases/assets"; do
  echo "$at" > "$H/fail-at"; refuses "" $V $P; unseen "a publish without an answer at '$at'"
done
clean
# What changes in the folder after the check is not what goes up.
cat > "$H/before" <<EOF
case "\$*" in *uploads*) echo changed >> "$D/$Z"; echo changed >> "$D/NOTES.md" ;; esac
EOF
cp "$D/NOTES.md" "$T/notes"; cp "$D/$Z" "$T/kept"
release $V $P; says "Published: https://github.com/demo/public"; says "does not hold commit"
! grep -q changed "$H"/files/* "$H/body" || fail "a changed file went up"
cp "$T/kept" "$D/$Z"; cp "$T/notes" "$D/NOTES.md"; rm "$H/before"
[ "$(drafts)" = false ] && [ "$(cat "$H/tags")" = "keystack-v$V 0123456789abcdef-their-head" ] || fail "not public, or the tag: $(cat "$H/tags")"
release $V $P; says "already published"
[ "$(grep -c "X PATCH" "$H/calls")" = 1 ] || fail "published twice"

# 6. Undo: the page and the tag go, the number stays used; cut off half way it goes on.
echo "DELETE repos/demo/public/git" > "$H/fail-at"; refuses "" $V --undo demo/public; rm "$H/fail-at"
[ "$(drafts)" = "" ] && [ -s "$H/tags" ] || fail "the half undo"
release $V --undo demo/public; says "Not taken back"; [ ! -s "$H/tags" ] || fail "the tag stayed"
release $V --undo demo/public; says "nothing to take back"
echo "keystack-v$V 0123456789abcdef-their-head" > "$H/tags"; refuses "was not published from here" $V --undo demo/public
refuses "was not published from here" $V --undo demo/other; [ -s "$H/tags" ] || fail "the tag of somebody else is gone"; clean
# A cut-off start leaves a draft of ours, which the next one removes; a last answer that is lost is looked up again.
echo "uploads" > "$H/fail-at"; refuses "" $V $P; rm "$H/fail-at"; [ "$(drafts)" = true ] || fail "no draft was left"
echo "releases/assets" > "$H/fail-at"; refuses "could not be downloaded" $V $P; says "Removed the unfinished draft"; rm "$H/fail-at"
printf 'case "$*" in *PATCH*) exit 0 ;; esac\n' > "$H/before"; refuses "does not show release" $V $P; unseen "a last step that did nothing"; rm "$H/before"
echo "--paginate" > "$H/fail-at"; refuses "nothing was taken back" $V --undo demo/public; rm "$H/fail-at"; release $V --undo demo/public; clean
mv "$D" "$T/moved"; refuses "not larger than the last one" $V

# 7. In the repository that holds the source, the tag stands on the commit that was built.
touch "$H/has-commit"; version 0.1.0-alpha2; pushed; touch "$T/commits-meanwhile"; built="$(g rev-parse HEAD)"
release 0.1.0-alpha2; jq -e --arg c "$built" '.commit == $c and (.whole_run | contains($c))' "$T/releases/0.1.0-alpha2/release.json" > /dev/null || fail "proved one commit, built another"
echo "commits/" > "$H/fail-at"; refuses "did not say whether" 0.1.0-alpha2 $P; unseen "an unclear answer about the commit"; rm "$H/fail-at"
release 0.1.0-alpha2 $P; [ "$(cat "$H/tags")" = "keystack-v0.1.0-alpha2 $built" ] || fail "the tag is not on the commit"

# 8. A private repository: the same checks, and no download without a login, which could not work there.
clean; echo true > "$H/private"; : > "$H/calls"; version 0.1.0-alpha3; pushed; release 0.1.0-alpha3
Q="--publish-private demo/private"
mv "$T/bin/curl" "$T/curl"; printf '#!/bin/bash\ntouch %s/no-login; exit 22\n' "$T" > "$T/bin/curl"; chmod +x "$T/bin/curl"
rm "$H/has-commit"; refuses "push it first" 0.1.0-alpha3 $Q; touch "$H/has-commit"
printf 'case "$*" in *uploads*) echo false > "$H/private" ;; esac\n' > "$H/before"
refuses "is public" 0.1.0-alpha3 $Q; unseen "a private release"; rm "$H/before"; echo true > "$H/private"
release 0.1.0-alpha3 $Q; says "for the members of demo/private only"
[ "$(cat "$H/tags")" = "keystack-v0.1.0-alpha3 $(g rev-parse HEAD)" ] && [ ! -e "$T/no-login" ] || fail "the checks of a private release"
release 0.1.0-alpha3 $Q; says "already published"
release 0.1.0-alpha3 --undo demo/private; says "Taken back"
echo "release-mac.sh: versions, refusals, cut-off starts, publish and undo"
