# shellcheck shell=bash
# Order of Keystack's version numbers: 1.2.3-alpha2 < 1.2.3-alpha10 < 1.2.3-beta1 < 1.2.3-rc1 < 1.2.3.
# Strict on purpose: no "v", no leading zeros, nothing after the number.

# release_key VERSION: a word that sorts like the version; fails when it is none.
release_key() {
  local part='(0|[1-9][0-9]{0,5})' rank=4
  [[ $1 =~ ^$part\.$part\.$part(-(alpha|beta|rc)([1-9][0-9]{0,5}))?$ ]] || return 1
  case "${BASH_REMATCH[5]}" in alpha) rank=1 ;; beta) rank=2 ;; rc) rank=3 ;; esac
  printf '%06d%06d%06d%d%06d\n' "${BASH_REMATCH[1]}" "${BASH_REMATCH[2]}" "${BASH_REMATCH[3]}" "$rank" "${BASH_REMATCH[6]:-0}"
}

# release_newer A B: is A larger than B?
release_newer() { [[ "$(release_key "$1")" > "$(release_key "$2")" ]]; }

# release_highest: the largest version among the lines of the input; other lines are skipped.
release_highest() {
  local line key best='' top=''
  while IFS= read -r line; do
    key="$(release_key "$line")" || continue
    if [[ $key > $top ]]; then top=$key best=$line; fi
  done
  printf '%s' "$best"
}
