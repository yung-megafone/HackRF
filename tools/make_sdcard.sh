#!/usr/bin/env bash
# Put everything Mayhem needs on a mounted SD card (or into any folder).
#   tools/make_sdcard.sh /media/you/SDCARD
# Adds and overwrites files; deletes only old apps in APPS/.
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
dest=${1:?usage: tools/make_sdcard.sh DEST}
[ -d "$dest" ] || { echo "$dest is not a folder"; exit 1; }
[ -f "$root/out/VERSION" ] || { echo "run tools/build.sh first"; exit 1; }
version=$(cat "$root/out/VERSION")

cp -r "$root/mayhem-firmware/sdcard/." "$dest/"
mkdir -p "$dest/APPS" "$dest/FIRMWARE" "$dest/CAPTURES"
rm -f "$dest"/APPS/*.ppma "$dest"/APPS/*.ppmp  # stale apps show as errors in the menu
cp "$root"/out/APPS/* "$dest/APPS/"
cp "$root/out/portapack-mayhem_OCI.ppfw.tar" "$dest/FIRMWARE/$version.ppfw.tar"
sync
echo "$dest: $(ls "$dest/APPS" | wc -l) apps, firmware $version"
