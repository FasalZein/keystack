#!/bin/bash
# macOS: the folder writes on real exFAT, FAT32 and APFS disk images, mounted hidden and ejected again.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d "${TMPDIR:-/tmp}/ks-disks.XXXXXX")
mounted=""
trap '[ -z "$mounted" ] || hdiutil detach -quiet -force "$mounted"; rm -r "$work"' EXIT
cc -Wall -Wextra -Werror tests/folder_write_test.c -o "$work/test"
for disk in "ExFAT" "MS-DOS FAT32" "APFS"; do
    hdiutil create -quiet -ov -size 40m -fs "$disk" -volname KSTEST "$work/disk.dmg"
    mkdir -p "$work/mount"
    hdiutil attach -quiet -nobrowse -mountpoint "$work/mount" "$work/disk.dmg"
    mounted="$work/mount"
    echo "$disk: $("$work/test" "$work/mount")"
    hdiutil detach -quiet "$work/mount"
    mounted=""
done
