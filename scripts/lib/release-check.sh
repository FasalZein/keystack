# shellcheck shell=sh
# Sourced by the release-*.sh scripts (POSIX sh). Each check prints the reason and returns 1.

is_single_line() {
  case $1 in
    *'
'*) return 1 ;;
  esac
  return 0
}

# check_version VERSION [CHANNELS]: semver X.Y.Z. With CHANNELS (an ERE such as 'beta|dev'),
# X.Y.Z-CHANNEL.N is good too.
check_version() {
  if is_single_line "$1" && printf '%s\n' "$1" |
    LC_ALL=C grep -Eq "^((0|[1-9][0-9]*)\.){2}(0|[1-9][0-9]*)${2:+(-($2)\.[0-9]+)?}\$"; then
    return 0
  fi
  echo "Invalid version: $1 (expected stable semver X.Y.Z${2:+ or X.Y.Z-($2).N})" >&2
  return 1
}

check_sha256() {
  if is_single_line "$1" && printf '%s\n' "$1" | LC_ALL=C grep -Eq '^[0-9a-f]{64}$'; then return 0; fi
  echo "Invalid SHA-256: $1 (expected 64 lowercase hex characters)" >&2
  return 1
}

# check_filled FILE LABEL: a rendered template keeps no @PLACEHOLDER@.
check_filled() {
  if LC_ALL=C grep -q '@[A-Z0-9_]*@' "$1"; then
    echo "$2 has an unfilled placeholder." >&2
    return 1
  fi
}
