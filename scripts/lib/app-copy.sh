# shellcheck shell=bash
# Sourced by the scripts that package a renamed copy of a built Keystack.app (macOS).

# app_copy SRC_APP DEST_APP NAME ID [EXECUTABLE]: copy the bundle and rename it. The copy no
# longer claims the app's URL schemes. Refuses an existing destination, including a symlink.
# With EXECUTABLE, the caller writes that launcher into Contents/MacOS before it signs.
app_copy() {
  mkdir "$2"
  cp -Rc "$1/Contents" "$2/Contents"
  /usr/libexec/PlistBuddy -c "Set :CFBundleIdentifier $4" \
    -c "Set :CFBundleName $3" -c "Set :CFBundleDisplayName $3" \
    ${5:+-c "Set :CFBundleExecutable $5"} -c 'Delete :CFBundleURLTypes' "$2/Contents/Info.plist"
}

# app_sign PATH [codesign option...]: sign ad hoc, without a signing identity.
app_sign() {
  local path=$1
  shift
  codesign --force --timestamp=none --sign - "$@" "$path"
}
