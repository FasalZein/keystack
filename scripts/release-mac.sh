#!/usr/bin/env bash
# A Keystack release for the Mac, made on this Mac: no CI minutes, no Apple certificate (sealed ad hoc).
#   scripts/release-mac.sh VERSION                        make the folder; publishes nothing
#   scripts/release-mac.sh VERSION --publish OWNER/REPO   second step: put that folder on GitHub as a pre-release
#   scripts/release-mac.sh VERSION --publish-private OWNER/REPO   the same in a private repository: only its members see it
#   scripts/release-mac.sh VERSION --undo OWNER/REPO      take a published one back, as far as that goes
# Folders: ${KEYSTACK_RELEASES:-~/keystack-releases}/VERSION. A start that was cut off leaves only .work there;
# the next start throws it away and begins clean. A folder with the name of a version is always complete.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
. "$ROOT/scripts/lib/release-version.sh"
say() { printf '%s\n' "$*"; }
fail() { echo "release-mac.sh: $*" >&2; exit 1; }
usage() { echo "usage: scripts/release-mac.sh VERSION [--publish OWNER/REPO | --publish-private OWNER/REPO | --undo OWNER/REPO]" >&2; exit 2; }
[ $# = 1 ] || [ $# = 3 ] || usage
VERSION=$1 ACTION=${2:-make} REPO=${3:-}
release_key "$VERSION" >/dev/null || fail "'$VERSION' is no version; write 1.2.3 or 1.2.3-alpha4 (beta, rc)"
case "$ACTION" in
  make) ;;
  --publish | --publish-private | --undo) [[ $REPO =~ ^[A-Za-z0-9-]+/[A-Za-z0-9._-]+$ ]] || usage ;;
  *) usage ;;
esac
OUT="${KEYSTACK_RELEASES:-$HOME/keystack-releases}"
mkdir -p "$OUT"
OUT="$(cd "$OUT" && pwd)"
DONE="$OUT/$VERSION" WORK="$OUT/.work" LEDGER="$OUT/published.tsv"
ZIP="Keystack-$VERSION-macos-arm64.zip" TAG="keystack-v$VERSION"
# The system lets go of this lock when the last process of a start has ended, also after a crash.
exec 9> "$OUT/.lock"
lockf -s -t 0 9 || fail "another release is being made in $OUT; wait for it"

# The finished folder is what its own record says: one version, one commit, the same bytes.
# Sets SUM_ZIP, SUM_ALPHA and COMMIT_MADE from the record: what is compared later is compared with these.
folder_ok() { # [COPY of the folder]
  local dir=${1:-$DONE}
  [ -f "$dir/release.json" ] || fail "there is no finished release in $DONE; run scripts/release-mac.sh $VERSION first"
  [ "$(jq -r .version "$dir/release.json")" = "$VERSION" ] || fail "$DONE holds another version"
  SUM_ZIP="$(jq -r .sha256 "$dir/release.json")" SUM_ALPHA="$(jq -r .alpha_sha256 "$dir/release.json")" COMMIT_MADE="$(jq -r .commit "$dir/release.json")"
  [ "$(sum_of "$dir/$ZIP")" = "$SUM_ZIP" ] || fail "$DONE/$ZIP is not the file that was tested"
  [ "$(cat "$dir/$ZIP.sha256")" = "$SUM_ZIP  $ZIP" ] || fail "$DONE/$ZIP.sha256 was changed"
  [ "$(sum_of "$dir/NOTES.md")" = "$(jq -r .notes_sha256 "$dir/release.json")" ] || fail "$DONE/NOTES.md was changed"
  [ "$(sum_of "$dir/ALPHA.md")" = "$SUM_ALPHA" ] || fail "$DONE/ALPHA.md was changed"
}
sum_of() { shasum -a 256 < "$1" | cut -c1-64; }

# --- Publish and undo: only the folder and GitHub, never the source tree. ---
# Every step names the release by its number (id), and only numbers this folder wrote down are ever changed or deleted.
# published.tsv: VERSION, what, OWNER/REPO, time, id of the release, commit of its tag.
export GH_PROMPT_DISABLED=1
unset GH_FORCE_TTY CLICOLOR_FORCE
releases() { gh api --paginate "repos/$REPO/releases?per_page=100" | jq -se 'if length > 0 and all(.[]; type == "array") then add else error("no list of releases") end'; }
# The commit our tag stands on, or nothing. A failed question is a failure, not "no tag".
tag_commit() { gh api "repos/$REPO/git/matching-refs/tags/$TAG" | jq -er --arg r "refs/tags/$TAG" 'if type == "array" then [.[] | select(.ref == $r) | .object.sha][0] // "" else error("no list of tags") end'; }
note() { printf '%s\t%s\t%s\t%s\t%s\t%s\n' "$VERSION" "$1" "$REPO" "$(date -u +%Y-%m-%dT%H:%M:%SZ)" "$2" "$3" >> "$LEDGER"; }
noted() { # FIELDS (awk): of every line for this version and repository
  [ ! -f "$LEDGER" ] || awk -F '\t' -v v="$VERSION" -v r="$REPO" '$1 == v && $3 == r { print '"$1"' }' "$LEDGER"
}
ours() { noted '$5' | grep -qxF -- "$1"; }

# Asked again before the last step: a repository can change while the files go up.
right_audience() {
  local private
  private="$(gh api "repos/$REPO" | jq -r .private)" || fail "GitHub did not answer; nothing was published"
  case "$ACTION/$private" in
    --publish/false | --publish-private/true) ;;
    --publish/true) fail "$REPO is private: a friend would meet 'Page not found'. Name a public repository, or use --publish-private" ;;
    --publish-private/false) fail "$REPO is public: everybody would see the release. Use --publish if you want that" ;;
    *) fail "GitHub did not say whether $REPO is private; nothing was published" ;;
  esac
}

# The commit the tag will stand on: the one that was built, or the head of a repository that only holds downloads.
tag_target() {
  local said
  if said="$(gh api "repos/$REPO/commits/$COMMIT_MADE" 2>&1)"; then TARGET=$COMMIT_MADE; return; fi
  case "$said" in *"HTTP 422"* | *"HTTP 404"*) ;; *) fail "GitHub did not say whether $REPO holds commit ${COMMIT_MADE:0:12}; nothing was published" ;; esac
  [ "$ACTION" = --publish ] || fail "$REPO does not hold commit ${COMMIT_MADE:0:12}; push it first"
  TARGET="$(gh api "repos/$REPO/commits/HEAD" | jq -er .sha)" || fail "GitHub did not name the newest commit of $REPO"
  say "$REPO does not hold commit ${COMMIT_MADE:0:12}: the tag will stand on its newest commit, ${TARGET:0:12}."
}

publish() {
  local list there id highest tag drafts
  SEND="$(mktemp -d "$OUT/.send.XXXXXX")"
  trap 'rm -rf "$SEND"' EXIT
  # What goes up is a copy that was checked, so a change of the folder in between reaches nobody.
  [ ! -d "$DONE" ] || cp "$DONE"/* "$SEND/"
  folder_ok "$SEND"
  right_audience
  list="$(releases)" || fail "GitHub did not answer; nothing was published"
  tag="$(tag_commit)" || fail "GitHub did not answer; nothing was published"
  there="$(jq -r --arg t "$TAG" '.[] | select(.tag_name == $t and (.draft | not)) | .id' <<< "$list")"
  if [ -n "$there" ]; then
    ours "$there" || fail "$REPO has a release $TAG that was not made from this folder; look at it"
    TARGET="$(noted '$5 "\t" $6' | grep "^$there	" | tail -1 | cut -f2)"
    compare "$there" published
    confirm "$there"
    say "$VERSION is already published on $REPO, with the same bytes."
    return
  fi
  [ -z "$tag" ] || fail "$REPO has a tag $TAG without a release; look at it, or raise VERSION"
  highest="$(jq -r '.[] | select(.draft | not) | .tag_name' <<< "$list" | sed -n 's/^keystack-v//p' | release_highest)"
  [ -z "$highest" ] || release_newer "$VERSION" "$highest" || fail "$REPO already has $highest, which is not older than $VERSION"
  # A draft of ours is what an interrupted publish leaves: nobody else saw it, so begin again.
  drafts="$(jq -r --arg t "$TAG" '.[] | select(.tag_name == $t and .draft) | .id' <<< "$list")"
  for id in $drafts; do ours "$id" || fail "$REPO has a draft for $TAG that is not in $LEDGER (release number $id). Somebody made it, or a start was cut off in its first second: look at it and delete it there"; done
  for id in $drafts; do
    gh api -X DELETE "repos/$REPO/releases/$id" > /dev/null
    say "Removed the unfinished draft of an earlier try."
  done
  tag_target
  id="$(jq -n --arg tag "$TAG" --arg name "Keystack $VERSION" --arg at "$TARGET" --rawfile body "$SEND/NOTES.md" \
    '{tag_name: $tag, target_commitish: $at, name: $name, body: $body, draft: true, prerelease: true}' |
    gh api -X POST "repos/$REPO/releases" --input - | jq -er '.id | numbers')" || fail "GitHub made no draft; nothing was published"
  note draft "$id" "$TARGET"
  for name in "$ZIP" "$ZIP.sha256" ALPHA.md; do
    gh api -X POST "https://uploads.github.com/repos/$REPO/releases/$id/assets?name=$name" -H "Content-Type: application/octet-stream" --input "$SEND/$name" > /dev/null
  done
  compare "$id" draft
  right_audience
  tag="$(tag_commit)" || fail "GitHub did not answer; nothing was published"
  [ -z "$tag" ] || fail "somebody made a tag $TAG on $REPO meanwhile; nothing was published"
  note publishing "$id" "$TARGET"
  gh api -X PATCH "repos/$REPO/releases/$id" -F draft=false -F prerelease=true > /dev/null
  confirm "$id"
  note publish "$id" "$TARGET"
  say "Published$([ "$ACTION" = --publish ] || echo " for the members of $REPO only"): https://github.com/$REPO/releases/tag/$TAG"
}

# Look at what stands there now, instead of believing the answer of the last step.
confirm() { # ID
  local take="Look at it, or: scripts/release-mac.sh $VERSION --undo $REPO" got
  gh api "repos/$REPO/releases/$1" | jq -e --arg t "$TAG" '.draft == false and .tag_name == $t' > /dev/null || fail "GitHub does not show release $TAG as published. $take"
  got="$(tag_commit)" || fail "GitHub did not say where the tag $TAG stands. $take"
  [ "$got" = "$TARGET" ] || fail "$TAG is published, but its tag stands on ${got:-nothing}, not on $TARGET. $take"
  (right_audience) || fail "$TAG is PUBLISHED, and the repository is not what it was. $take"
  [ "$ACTION" = --publish ] || return 0
  # As a friend gets it: without any login.
  got="$(curl -fsSL --retry 5 --retry-all-errors "https://github.com/$REPO/releases/download/$TAG/$ZIP" | shasum -a 256 | cut -c1-64)" || got=
  [ "$got" = "$SUM_ZIP" ] || fail "$VERSION is PUBLIC, but a download without login does not give the tested file. $take"
}

# Download what this release holds on GitHub and hold it against the record of the build.
compare() { # ID WORD
  local down files name want file
  down="$SEND/down"
  mkdir -p "$down"
  files="$(gh api "repos/$REPO/releases/$1" | jq -er '.assets | arrays | .[] | "\(.id)\t\(.name)"')" || fail "the $2 release could not be read again"
  [ "$(cut -f2 <<< "$files" | LC_ALL=C sort)" = "$(printf '%s\n' "$ZIP" "$ZIP.sha256" ALPHA.md | LC_ALL=C sort)" ] || fail "the $2 release does not hold exactly our three files"
  while IFS=$'\t' read -r file name; do
    gh api -H "Accept: application/octet-stream" "repos/$REPO/releases/assets/$file" > "$down/$name" < /dev/null || fail "$name of the $2 release could not be downloaded again"
    case "$name" in
      "$ZIP") want=$SUM_ZIP ;;
      ALPHA.md) want=$SUM_ALPHA ;;
      *) want="$(printf '%s  %s\n' "$SUM_ZIP" "$ZIP" | shasum -a 256 | cut -c1-64)" ;;
    esac
    [ "$(sum_of "$down/$name")" = "$want" ] || fail "$name on GitHub ($2) is not the tested file"
  done <<< "$files"
  say "Downloaded again from the $2 release: the same bytes."
}

undo() {
  local list mine id tag last count=0
  list="$(releases)" || fail "GitHub did not answer; nothing was taken back"
  tag="$(tag_commit)" || fail "GitHub did not answer; nothing was taken back"
  mine="$(jq -r --arg t "$TAG" '.[] | select(.tag_name == $t) | .id' <<< "$list")"
  [ -n "$mine$tag" ] || { say "$REPO has no release and no tag $TAG: nothing to take back."; return; }
  for id in $mine; do ours "$id" || fail "release $TAG on $REPO (number $id) was not made from this folder; not touched"; done
  # The tag is ours when the last thing that happened here was a publish, and it stands where that put it.
  last="$(noted '$2 "\t" $6' | tail -1)"
  if [ -n "$tag" ]; then
    case "$last" in "publishing	$tag" | "publish	$tag") ;; *) fail "the tag $TAG on $REPO was not published from here; not touched" ;; esac
  fi
  count="$(jq --arg t "$TAG" --arg z "$ZIP" '[.[] | select(.tag_name == $t) | .assets[] | select(.name == $z) | .download_count] | add // 0' <<< "$list")"
  for id in $mine; do gh api -X DELETE "repos/$REPO/releases/$id" > /dev/null; done
  if [ -n "$tag" ]; then gh api -X DELETE "repos/$REPO/git/refs/tags/$TAG" > /dev/null; fi
  list="$(releases)" && tag="$(tag_commit)" || fail "GitHub did not answer at the end; start --undo again"
  [ "$(jq --arg t "$TAG" 'map(select(.tag_name == $t)) | length' <<< "$list")" = 0 ] || fail "the release is still on $REPO"
  [ -z "$tag" ] || fail "the release is gone, the tag $TAG is still on $REPO; start --undo again"
  note undo - -
  say "Taken back from $REPO: the release page, its files and the tag."
  say "Not taken back: copies people already have (the zip was downloaded $count times, tests of this script included), and mails GitHub sent to watchers."
  say "Number $VERSION is used up for any other file. Tell your friends, and give the repair a higher number. The folder $DONE stays."
}

case "$ACTION" in
  --publish | --publish-private) publish; exit ;;
  --undo) undo; exit ;;
esac

# --- Make the folder. ---
[ "$(uname -s)/$(uname -m)" = Darwin/arm64 ] || fail "needs a Mac with an Apple chip"
cd "$ROOT"
# A linked .toolchain is no source: the compiler is checked by its own sum below.
dirty() {
  local state
  state="$(git -C "$1" status --porcelain --untracked-files=all)" || return 1
  grep -vxF '?? .toolchain' <<< "$state" || :
}
# The notes without the head between two lines of ---, which GitHub would show as a headline.
notes_text() { awk 'NR == 1 && $0 == "---" { head = 1; next } head { if ($0 == "---") head = 0; next } started || NF { started = 1; print }' "$1"; }
STATE="$(dirty "$ROOT")" || fail "git cannot say whether the tree is clean"
[ -z "$STATE" ] || fail "the tree has changes that are not committed:
$STATE"
COMMIT="$(git rev-parse HEAD)"
git rev-parse -q --verify refs/remotes/keystack/main > /dev/null || fail "no keystack/main here; run: git fetch keystack main"
git merge-base --is-ancestor "$COMMIT" refs/remotes/keystack/main || fail "commit ${COMMIT:0:12} is not on keystack main, as far as this Mac knows. Was it pushed? Then: git fetch keystack main"
IN_FILE="$(tr -d '[:space:]' < VERSION)"
[ "$IN_FILE" = "$VERSION" ] || fail "the file VERSION says $IN_FILE, not $VERSION; change and commit it first"
NOTES="docs/releases/$VERSION.md"
[ -f "$NOTES" ] && notes_text "$NOTES" | grep '[^[:space:]]' > /dev/null || fail "missing release notes: write $NOTES"
if [ -e "$DONE" ]; then
  folder_ok
  [ "$(jq -r .commit "$DONE/release.json")" = "$COMMIT" ] || fail "$VERSION was already made from commit $(jq -r .commit "$DONE/release.json" | cut -c1-12). Somebody may have it: raise VERSION, or move $DONE away when nobody got it"
  say "$VERSION is already made from this commit, and its files are whole: $DONE"
  exit
fi
LAST="$({ git tag -l 'keystack-v*' | sed 's/^keystack-v//'; cut -f1 "$LEDGER" 2>/dev/null || :; ls "$OUT"; } | release_highest)"
[ -z "$LAST" ] || release_newer "$VERSION" "$LAST" || fail "$VERSION is not larger than the last one, $LAST"
. "$ROOT/scripts/toolchain.sh"
_sb_sha256_matches "$BLOOD" "$BLOOD_MACOS_SHA256" || fail "$BLOOD is not the pinned compiler $BLOOD_TAG"

rm -rf "$WORK"
mkdir -p "$WORK/logs" "$WORK/release"
SRC="$WORK/src" STARTED="$(date -u +%Y-%m-%dT%H:%M:%SZ)" TIMES='{}'
step() {
  local name=$1 words=$2 begin=$SECONDS took code=0
  shift 2
  printf '%-44s' "$words"
  # Not inside an "if": bash would then run on after a failed line of the step.
  set +e
  (set -e; "$@") > "$WORK/logs/$name.log" 2>&1 < /dev/null
  code=$?
  set -e
  if [ "$code" != 0 ]; then
    echo "FAILED"
    tail -15 "$WORK/logs/$name.log" >&2
    fail "stopped at '$words'; no release was made. Whole log: $WORK/logs/$name.log"
  fi
  took=$((SECONDS - begin))
  echo "$took s"
  TIMES="$(jq -c --arg n "$name" --argjson t "$took" '. + {($n): $t}' <<< "$TIMES")"
}
checkout() {
  # --shared borrows the objects, so this copies no history.
  git clone -q --shared --no-checkout "$ROOT" "$SRC"
  git -C "$SRC" checkout -q --detach "$COMMIT"
  echo .toolchain >> "$SRC/.git/info/exclude"
  ln -s "$(cd "$(dirname "$BLOOD")/.." && pwd)" "$SRC/.toolchain"
  # package-mac.sh looks for these words in the app; a name set only in this repository counts too.
  local key value
  for key in user.name user.email; do
    if value="$(git config "$key")"; then git -C "$SRC" config "$key" "$value"; fi
  done
}
# Nothing from the caller's shell may turn this into another build or another proof.
clean_env() {
  (cd "$SRC" && env -i HOME="$HOME" PATH="$PATH" USER="${USER:-}" TMPDIR="${TMPDIR:-/tmp}" ${DEVELOPER_DIR:+DEVELOPER_DIR="$DEVELOPER_DIR"} \
    LANG=en_US.UTF-8 BLOOD_JOBS="${BLOOD_JOBS:-2}" "$@")
}
build() {
  clean_env SWITCHBLADE_RUN_TESTS=0 ./scripts/build.sh --release --unsigned
  [ -z "$(git -C "$SRC" status --porcelain --untracked-files=all || echo "git status failed")" ] || { git -C "$SRC" status --short; echo "the build changed the sources: what was tested is not what was built"; return 1; }
}
in_src() { (cd "$SRC" && "$@"); }
say "Keystack $VERSION from commit ${COMMIT:0:12}"
step checkout "Clean checkout" checkout
# Asked in the checkout that is built, so the answer cannot be about other files.
if ! PROOF="$(clean_env SWITCHBLADE_PROOFS="$(cd "$(git rev-parse --git-common-dir)" && pwd)/test-proofs" ./scripts/test.sh --proved 2>&1)"; then
  printf '%s\n' "$PROOF" | tail -3 >&2
  rm -rf "$WORK"
  fail "this tree has no green whole run. Make one with: ./scripts/test.sh"
fi
step build "Release build" build
step live "Live test, hidden" in_src ./scripts/test-live.sh
step package "Seal and pack" in_src ./scripts/package-mac.sh "$WORK/release"
step check "Check the unpacked zip again" in_src ./scripts/package-mac.sh --check "$WORK/release/$ZIP"
step start "Start the packed app in an empty home" in_src ./scripts/test-packed-mac.sh "$WORK/release/$ZIP"

notes_text "$SRC/$NOTES" > "$WORK/release/NOTES.md"
sum() { sum_of "$WORK/release/$1"; }
jq -n --arg version "$VERSION" --arg commit "$COMMIT" --arg tree "$(git rev-parse "$COMMIT^{tree}")" --arg zip "$ZIP" \
  --arg sha256 "$(sum "$ZIP")" --arg notes "$(sum NOTES.md)" --arg alpha "$(sum ALPHA.md)" \
  --arg compiler "Blood $BLOOD_TAG $BLOOD_COMMIT" --arg compiler_sha "$BLOOD_MACOS_SHA256" \
  --arg xcode "$(xcodebuild -version 2>/dev/null | paste -sd' ' - || :)" --arg macos "$(sw_vers -productVersion) $(sw_vers -buildVersion)" \
  --arg proof "$PROOF" --arg started "$STARTED" --argjson seconds "$TIMES" --argjson total "$SECONDS" \
  '{version: $version, commit: $commit, tree: $tree, zip: $zip, sha256: $sha256, notes_sha256: $notes, alpha_sha256: $alpha,
    compiler: $compiler, compiler_sha256: $compiler_sha, xcode: $xcode, macos: $macos, whole_run: $proof,
    sealed: "ad hoc, not notarized", started: $started, seconds: $seconds, total_seconds: $total}' > "$WORK/release/release.json"
# One rename: the folder is there whole or not at all.
mv "$WORK/release" "$DONE"
rm -rf "$WORK"
folder_ok
say "Done in $SECONDS s: $DONE"
say "$(cat "$DONE/$ZIP.sha256")"
say "Nothing was published. To do that: scripts/release-mac.sh $VERSION --publish OWNER/REPO"
