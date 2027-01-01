# Sourced by the offscreen flow scripts; needs $bin and jq.
# look JQ_FILTER ARG...: open the demo with ARG..., ask `ctl inspect` for its screen, and fail when the
# layout audit warns or JQ_FILTER is not true of the answer's data. Nothing is drawn on the real screen.
# The resident demo ignores --headless-query, so its text is typed through a deep link.
look() {
  local filter=$1 dir sock pid ok=0 arg last='' mode='' query=''
  shift
  for arg in "$@"; do
    case "$last" in
      --headless-mode) mode=$arg ;;
      --headless-query) query=$arg ;;
    esac
    last=$arg
  done
  dir=$(mktemp -d "/tmp/ks-look.XXXXXXXX")
  sock="$dir/s"
  mkfifo "$dir/ready"
  "$bin" --demo --headless-daemon --socket "$sock" "$@" >"$dir/ready" &
  pid=$!
  exec 5<"$dir/ready"
  IFS= read -r -t 30 _ <&5 &&
    { [ -z "$query" ] ||
      "$bin" ctl --socket "$sock" open "switchblade://mode/${mode:-root}?q=$(jq -rn --arg q "$query" '$q | @uri')" >"$dir/open.json"; } &&
    "$bin" ctl --socket "$sock" inspect >"$dir/tree.json" &&
    jq -e "(.data.audit_warnings == []) and (.data | $filter)" "$dir/tree.json" >/dev/null || ok=1
  if [ "$ok" != 0 ]; then
    echo "look failed: $filter ($*)" >&2
    jq -c '.data | {mode, query, card, audit_warnings, labels: [.elements[]?.label]}' "$dir/tree.json" >&2 || true
  fi
  kill "$pid" 2>/dev/null || true
  wait "$pid" 2>/dev/null || true
  exec 5<&-
  rm -rf -- "$dir"
  return "$ok"
}
