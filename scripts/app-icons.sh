#!/usr/bin/env bash
# Rebuild every app icon file from its drawing. macOS with Xcode; resvg and ImageMagick on PATH.
#   assets/AppIcon.icon, assets/app-icon/macos   Icon Composer documents (-small: 32 px, -tiny: 16 px)
#   assets/app-icon/{windows,linux}              SVG, with the same cuts
#   assets/app-icon/mark.svg                     the plain K of the menu bar and tray
# The launcher's own pictures of both icons come from tools/gen_ember.blood.
set -euo pipefail
cd "$(dirname "$0")/.."
src=assets/app-icon
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

png() { resvg -w "$2" "$1" "$3"; }

# A bundle icon named AppIcon, with every size, from one Icon Composer document.
compile() {
  mkdir -p "$tmp/$2/out"
  cp -R "$1" "$tmp/$2/AppIcon.icon"
  xcrun actool "$tmp/$2/AppIcon.icon" --compile "$tmp/$2/out" --platform macosx --minimum-deployment-target 15.0 \
    --app-icon AppIcon --output-partial-info-plist "$tmp/$2/info.plist" --output-format human-readable-text >"$tmp/$2/log"
  iconutil -c iconset "$tmp/$2/out/AppIcon.icns" -o "$tmp/$2/icon.iconset"
}
compile assets/AppIcon.icon full
compile $src/macos/ember-dark-small.icon small
compile $src/macos/ember-dark-tiny.icon tiny
cp "$tmp/full/out/Assets.car" assets/Assets.car

set="$tmp/AppIcon.iconset"
mkdir "$set"
for n in 16 32 128 256 512; do
  # Keep the Display P3 profile: the reds lie outside sRGB.
  magick $src/macos/ember-dark-1024.png -resize "${n}x$n" -depth 8 "$set/icon_${n}x$n.png"
  magick $src/macos/ember-dark-1024.png -resize "$((n * 2))x$((n * 2))" -depth 8 "$set/icon_${n}x$n@2x.png"
done
cp "$tmp/tiny/icon.iconset/icon_16x16.png" "$set/icon_16x16.png"
cp "$tmp/small/icon.iconset/icon_16x16@2x.png" "$set/icon_16x16@2x.png"
cp "$tmp/small/icon.iconset/icon_16x16@2x.png" "$set/icon_32x32.png"
iconutil -c icns "$set" -o assets/AppIcon.icns

for name in ember-dark white-ember; do
  # What the Dock shows while Keystack runs.
  magick $src/macos/$name-1024.png -resize 512x512 -depth 8 assets/icons/$name.png
  # Windows: narrow cuts from 48 px, wide ones for 24 and 32, the widest for 16.
  png $src/windows/$name-tiny.svg 16 "$tmp/16.png"
  for n in 24 32; do png $src/windows/$name-small.svg $n "$tmp/$n.png"; done
  for n in 20 40; do png $src/windows/$name-small.svg $n "$tmp/$n.png"; done
  for n in 48 64 128 256; do png $src/windows/$name.svg $n "$tmp/$n.png"; done
  magick "$tmp"/{16,20,24,32,40,48,64,128,256}.png packaging/windows/icons/$name.ico
  png $src/windows/$name.svg 512 packaging/windows/icons/$name.png
done
cp packaging/windows/icons/ember-dark.ico packaging/windows/switchblade.ico
cp packaging/windows/icons/ember-dark.ico src/switchblade.ico

png $src/linux/ember-dark-tiny.svg 16 packaging/linux/icons/16.png
for n in 24 32; do png $src/linux/ember-dark-small.svg $n packaging/linux/icons/$n.png; done
for n in 48 64 128 256 512; do png $src/linux/ember-dark.svg $n packaging/linux/icons/$n.png; done
png $src/linux/ember-dark.svg 1024 assets/AppIcon-1024.png

# The tray: white for a dark taskbar, black for a light one.
png assets/icons/keystack-symbolic.svg 48 assets/icons/keystack-tray.png
png $src/mark.svg 48 assets/icons/keystack-tray-dark.png
