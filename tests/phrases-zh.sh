#!/usr/bin/env bash
# Offscreen Root smoke flow. Usage: bash tests/phrases-zh.sh BINARY OUTPUT_DIRECTORY
set -eu
binary=${1:?provide a demo-capable binary}
output=${2:?provide an output directory}
bin=$binary
. "$(dirname "$0")/headless-look.sh"
mkdir -p "$output"
home="$(mktemp -d "${PI_SCRATCH:-${TMPDIR:-/tmp}}/phrases-zh.XXXXXX")"
trap 'rm -rf -- "$home"' EXIT
export HOME="$home" SWITCHBLADE_HOME="$home"
# shot PHRASE NAME [TEXT]: Root must answer PHRASE with a row (whose label holds TEXT) before its picture counts.
shot() {
    look ".mode == \"root\" and .query == \"$1\" and any(.elements[]; .role == \"row\" and (.label | contains(\"${3:-}\")))" --headless-query "$1"
    "$binary" --demo --headless-query "$1" --headless-render "$output/$2.png"
    test -s "$output/$2.png"
}
shot '倒計時１０分鐘' timer
shot '下午5点提醒我给妈妈打电话' reminder
shot '100美元換成台幣' currency
shot '１００元' ambiguous
shot '把早上好翻译成日语' translate
shot '熊猫' emoji
shot '新密碼' password
shot '80打八折' discount 64
shot '東京現在幾點' clock
shot '剪贴板' command Clipboard
shot 'What’s New' notes
shot 'release notes clipboard' filtered
shot 'quit keystack' quit
