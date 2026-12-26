#!/usr/bin/env bash
# Install the exact ARM GCC that upstream's dockerfile-nogit uses, checksum-pinned.
#   tools/get_toolchain.sh [DEST]   (default: ./toolchain)
set -euo pipefail
dest=${1:-"$(cd "$(dirname "$0")/.." && pwd)/toolchain"}
url='https://developer.arm.com/-/media/Files/downloads/gnu-rm/9-2019q4/gcc-arm-none-eabi-9-2019-q4-major-x86_64-linux.tar.bz2'
sha=bcd840f839d5bf49279638e9f67890b2ef3a7c9c7a9b25271e83ec4ff41d177a

if [ -x "$dest/bin/arm-none-eabi-gcc" ]; then
    echo "already installed: $dest"; exit 0
fi
tmp=$(mktemp); trap 'rm -f "$tmp"' EXIT
curl -fL --retry 3 -o "$tmp" "$url"
echo "$sha  $tmp" | sha256sum -c -
mkdir -p "$dest"
tar --strip=1 -xjf "$tmp" -C "$dest"
"$dest/bin/arm-none-eabi-gcc" --version | head -1
