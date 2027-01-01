#!/usr/bin/env bash
# Standalone launcher adapter tests, including Linux without GUI libraries.
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
source "$ROOT/scripts/toolchain.sh"
unset BLOOD_DB
cd "$ROOT/.build/exthost"
rm -rf adapter libs/plugin-host libs/bwasm
mkdir adapter
cp -R "$ROOT"/libs/{plugin-host,bwasm} libs/
cp "$ROOT"/src/jsext/*.blood "$ROOT/src/agent/child_pipe.blood" adapter/
cp "$ROOT/src/exthost/process_tests.blood.in" adapter/process_tests.blood
cp "$ROOT"/src/exthost/{search,form}.ts .
echo 'Package { name: "switchblade", deps: [Dep { name: "plugin" }, Dep { name: "plugin.host" }], caps: [.Process, .Env, .Fs, .Clock, .Stdio, .Scheduler] }' > adapter/package.blood
echo 'Workspace { members: ["core", "regex", "libs/plugin", "libs/recipe", "libs/bwasm", "libs/plugin-host", "worker", "expected", "adapter"] }' > workspace.blood
if [[ ${1:-} == bench ]]; then
    cp "$ROOT/src/exthost/bench.blood.in" adapter/bench.blood
    sed 's/name: "switchblade",/name: "switchblade", entry: "switchblade.main",/' adapter/package.blood > adapter/package.tmp
    mv adapter/package.tmp adapter/package.blood
    "$BLOOD" build switchblade.main -o adapter-bench
    ./adapter-bench
else
    "$BLOOD" test adapter/process_tests.blood
fi
