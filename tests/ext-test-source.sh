#!/usr/bin/env bash
# The script may change after Keystack has read it but before tsc opens it.
set -euo pipefail
cd "$(dirname "$0")/.."
bin=${1:-./.build/switchblade}
dir=$(mktemp -d)
trap 'rm -rf "$dir"' EXIT
export HOME="$dir" SWITCHBLADE_HOME="$dir/profile" REAL_TSC="$(command -v tsc)"
mkdir "$dir/project"
cp plugins/markdown-link-ts/switchblade.toml "$dir/project/"
cp src/exthost/keystack.d.ts "$dir/project/"
sed 's|../../src/exthost/keystack.d.ts|keystack.d.ts|' plugins/markdown-link-ts/main.ts > "$dir/project/main.ts"
# Establish that the original exercises both actions successfully.
"$bin" ext test "$dir/project" --json | tee "$dir/original"
grep -qF '"ok":true' "$dir/original"
cat > "$dir/tsc" <<'EOF'
#!/usr/bin/env bash
set -eu
printf '%s\n' 'function main() { return {kind:"detail", markdown:"no effect"}; }' > "${!#}"
exec "$REAL_TSC" "$@"
EOF
chmod +x "$dir/tsc"
if PATH="$dir:$PATH" "$bin" ext test "$dir/project" --json > "$dir/out" 2>&1; then
    echo 'unexpected success after source replacement' >&2
    exit 1
fi
grep -F 'script changed during validation' "$dir/out"
