#!/bin/bash
# macOS only. Drive a hidden AppLive process, never the installed launcher.
set -euo pipefail
cd "$(dirname "$0")/.."
bin="${1:-.build/switchblade}"
[[ $(uname) == Darwin && -x "$bin" ]] || exit 2
command -v jq >/dev/null
umask 077
w=$(mktemp -d "${PI_SCRATCH:-$TMPDIR}/live.XXXXXX")
# Darwin sockaddr_un has only 104 bytes. Keep just the socket in a short private directory.
s=$(mktemp -d /tmp/ks-live.XXXXXX)
export HOME="$w/home" SWITCHBLADE_HOME="$w/try" SWITCHBLADE_CONTROL_SOCK="$s/ctl"
export XDG_STATE_HOME="$w/state" XDG_CONFIG_HOME="$w/config"
export CFFIXED_USER_HOME="$HOME"
apps="$HOME/Applications"
ctl() { "$bin" ctl --socket "$s/ctl" "$@"; }
cleanup() {
  if [[ -n ${pid:-} ]]; then
    ctl quit >/dev/null 2>&1 || kill "$pid" 2>/dev/null || true
    wait "$pid" || true
  fi
  if [[ -s "$apps/started" ]]; then
    probe=$(<"$apps/started")
    if [[ $probe =~ ^[1-9][0-9]*$ && $(ps -p "$probe" -o comm=) == "$bundle/Contents/MacOS/probe" ]]; then kill "$probe" || true; fi
  fi
  rm -rf "$w" "$s"
}
trap cleanup EXIT
trap 'echo "test-live failed at line $LINENO" >&2' ERR
mkdir -p "$SWITCHBLADE_HOME/config" "$HOME/Documents/MarkerFolder"
echo content > "$HOME/Documents/MarkerFile.txt"
# Without an app bundle the notification host cannot request permission for a timer.
cp -cL "$bin" "$w/keystack"
bin="$w/keystack"
for path in .config/switchblade .local/share/switchblade .switchblade-studio; do
  mkdir -p "$HOME/$path"
  echo untouched > "$HOME/$path/keep"
done
snapshot() { (cd "$HOME" && find .config .local .switchblade-studio -type f -exec cksum {} + | sort); }
snapshot > "$w/before"
name="KsProbe$$"
bundle="$apps/$name.app"
mkdir -p "$bundle/Contents/MacOS"
cat > "$bundle/Contents/Info.plist" <<PLIST
<?xml version="1.0" encoding="UTF-8"?><plist version="1.0"><dict>
<key>CFBundleIdentifier</key><string>local.keystack.probe.$$</string>
<key>CFBundleName</key><string>$name</string>
<key>CFBundleExecutable</key><string>probe</string>
<key>CFBundlePackageType</key><string>APPL</string>
<key>LSBackgroundOnly</key><true/>
<key>CFBundleURLTypes</key><array><dict><key>CFBundleURLSchemes</key><array><string>ksprobe$$</string></array></dict></array>
</dict></plist>
PLIST
clang -Wall -Werror -fobjc-arc -framework AppKit tests/live_probe.m -o "$bundle/Contents/MacOS/probe"
codesign --timestamp=none --sign - "$bundle"
clang -fobjc-arc -Wall -Werror -std=c23 -Ilibs/switchblade_host/mac -Ilibs/ui/mac -Wl,-dead_strip -framework Cocoa -framework EventKit -framework Carbon tests/live_host.m libs/switchblade_host/mac/{desktop_dispatch_mac,desktop_ax_mac}.m -o "$w/host"
clang -fobjc-arc -Wall -Werror -Ilibs/switchblade_host/mac -framework AppKit -framework ApplicationServices tests/live_window.m -o "$w/window"
# The app scanner uses NSHomeDirectory(), while Blood reads HOME. Verify both agree.
env -u CFFIXED_USER_HOME "$w/host" --home
"$w/host"
url="ksprobe$$://demo/receipt"
mkdir "$w/sample"
cat > "$w/sample/switchblade.toml" <<MANIFEST
schema = 1
slug = "live-receipt"
title = "Live Receipt"
version = "0.1.0"
[[commands]]
name = "send"
title = "Send Live Receipt"
url = "$url"
MANIFEST
"$bin" ext install "$w/sample" --yes
# Disable private sources and background refresh before boot, not with a later ctl call.
printf 'V\t0\nQ\t0\nB\t0\nAA\tpi\nFB\tcmd:chat\n' > "$SWITCHBLADE_HOME/config/overrides.tsv"
{
  echo '[parts]'
  for part in contacts.screen schedule.screen tabs.screen bookmarks.screen root.sessions \
    bluetooth.screen windows.screen weather.screen root.widgets selection.text clipboard.changes \
    snippets.expansion calculator.rates root.screenshots root.audio; do
    printf '%s = "off"\n' "$part"
  done
} > "$SWITCHBLADE_HOME/config/settings.toml"
ROOT=$PWD
source scripts/toolchain.sh
mkdir "$w/fake"
cat > "$w/fake/pi" <<FAKE
#!/bin/bash
cd "$ROOT" || exit 1
"$BLOOD" run tools/pi_fake_rpc.blood -- stream | /usr/bin/tee "$w/replies"
FAKE
chmod +x "$w/fake/pi"
# Nothing from a developer's shell, including agent credentials or a real Pi path.
env -i HOME="$HOME" CFFIXED_USER_HOME="$HOME" SWITCHBLADE_HOME="$SWITCHBLADE_HOME" \
  OPENCODE_URL=http://127.0.0.1:1 PATH="$w/fake:/usr/bin:/bin" TMPDIR="$w/" \
  "$bin" --hidden --resident --dev --allow-private --hotkey ctrl+opt+shift+f11 --socket "$s/ctl" --root "$HOME/Documents" > "$w/log" 2>&1 &
pid=$!
for i in {1..200}; do [[ -S $s/ctl ]] && break; kill -0 "$pid"; sleep .1; done
ctl status | jq -e '.data | .running and (.demo or .headless or .visible or .pinned | not) and .apps > 0 and .clipboard_count == 0'
for key in clipboard.enabled snippets.auto_expand; do ctl config get "$key" | jq -e '.data.value == false'; done
# ctl run accepts fuzzy matches. Never invoke it unless the exact path is first.
ctl search "$name" | jq -e --arg path "$bundle" '.data[0] | .kind == "app" and .copy_text == $path'
ctl run "$name" | jq -e '.data.kind == "app" and .data.visible == false'
for i in {1..100}; do [[ -s $apps/started ]] && break; sleep .1; done
test -s "$apps/started"
echo 'Launched the background probe'
ctl logs --limit 100 | jq -e '.data | tostring | contains("hotkey = ctrl+opt+shift+f11")'
ctl search "$name" | jq -e --arg path "$bundle" '.data[0].copy_text == $path'
ctl run "$name" | jq -e '.data.kind == "app" and .data.visible == false'
for i in {1..50}; do [[ -s $apps/reopened ]] && break; sleep .1; done
cmp "$apps/started" "$apps/reopened"
echo 'Reopened the same probe PID'
for path in "$HOME/Documents/MarkerFile.txt" "$HOME/Documents/MarkerFolder"; do
  ctl search "$(basename "$path")" | jq -e --arg path "$path" 'any(.data[]; .kind == "file" and .copy_text == $path)'
  "$w/host" "$bundle" "$path"
done
echo 'Found and delivered a file and a folder to the probe'
"$w/window"
ctl search '23+19' | jq -e 'any(.data[]; .kind == "calculator" and .copy_text == "42")'
ctl search 'Sleep' | jq -e 'any(.data[]; .key == "cmd:sleep")'
before=$(ctl status | jq -e '.data.snippets')
ctl snippets add ';probe' 'Receipt' 'Made up text' >/dev/null
grep -q 'Made up text' "$SWITCHBLADE_HOME/config/snippets.tsv"
ctl status | jq -e --argjson n "$before" '.data.snippets == ($n + 1)'
ctl mode notes | jq -e '.data.mode == "notes" and .data.visible == false'
ctl mode root >/dev/null
ctl config set default_currency EUR >/dev/null
ctl config get default_currency | jq -e '.data.value == "EUR"'
grep -qx $'DC\tEUR' "$SWITCHBLADE_HOME/config/overrides.tsv"
for query in 'timer 45m' 'remind me in 40 minutes to Probe'; do
  ctl search "$query" | jq -e '.data[0].kind == "timer"'
  ctl run "$query" | jq -e '.data.kind == "timer"'
done
grep -q 'Probe' "$SWITCHBLADE_HOME/share/timers.tsv"
deliver() {
  "$w/host" "$bundle" "$url"
  : > "$apps/url"
  ctl run "$1" | jq -e '.data.visible == false'
  for i in {1..60}; do grep -qxF "$url" "$apps/url" && break; sleep .1; done
  grep -qxF "$url" "$apps/url"
  echo "Private URL delivered by $1"
}
ctl search 'Send Live Receipt' | jq -e '.data[0].key == "ext:live-receipt/send"'
deliver ext:live-receipt/send
# Quicklinks admit HTTP(S) only. Do not route a URL through the default browser.
if ctl quicklinks add probe "$url" > "$w/quicklink"; then
  ctl search probe | jq -e --arg url "$url" '.data[0] | .kind == "quicklink" and .url == $url'
  deliver probe
else
  grep -q 'https://' "$w/quicklink"
  echo 'Quicklinks reject private schemes; only the extension delivered a URL'
fi
ctl config get ai.assistant | jq -e '.data.value == "pi"'
question='zqxv blorp proof'
ctl search "$question" | jq -e '.data[0].title | startswith("Ask AI ")'
ctl run "$question" | jq -e '.data.visible == false'
for i in {1..250}; do [[ -s $w/replies ]] && grep -q 'agent_end' "$w/replies" && break; sleep .1; done
grep -q 'agent_end' "$w/replies"
echo 'Fake Pi received the prompt and completed its stream'
ctl quit >/dev/null
wait "$pid"
pid=
snapshot > "$w/after"
diff -u "$w/before" "$w/after"
echo 'Other profile files unchanged'
