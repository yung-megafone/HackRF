#!/usr/bin/env bash
# Build Mayhem with the apps in apps/ and the changes in patches/ added.
#   tools/build.sh             patched firmware + every app, output in out/
#   tools/build.sh --baseline  upstream only, no apps or patches, output in out-baseline/
#   LAB_EXTRA=<dir>            also add the apps, patches and M4 images kept in <dir>
#   JOBS=4 limits parallel compiles (each C++ job can need ~500 MB of RAM)
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
fw=${FW_DIR:-$root/mayhem-firmware}
[ -d "$root/toolchain/bin" ] && export PATH="$root/toolchain/bin:$PATH"

for t in arm-none-eabi-gcc cmake ninja python3 lz4 dfu-suffix; do
    command -v "$t" >/dev/null || { echo "missing: $t (see README, Setup)"; exit 1; }
done

if [ "${1:-}" = --baseline ]; then
    build=$root/build-baseline out=$root/out-baseline
    python3 "$root/tools/overlay.py" remove --fw "$fw"
else
    build=$root/build out=$root/out
    python3 "$root/tools/overlay.py" apply --fw "$fw"
fi

# The firmware refuses .ppma files whose version hash differs from its own.
# Pinning the version to the upstream commit and the patches keeps rebuilt apps
# loadable, and refuses apps from a build with other patches.
export VERSION_STRING="lab-$(git -C "$fw" rev-parse --short=8 HEAD)"
shopt -s nullglob
patches=("$root"/patches/*.patch ${LAB_EXTRA:+"$LAB_EXTRA"/patches/*.patch})
shopt -u nullglob
if [ "${1:-}" != --baseline ] && [ ${#patches[@]} -gt 0 ]; then
    VERSION_STRING+="-$(cat "${patches[@]}" | sha256sum | head -c 6)"
fi
# Upstream embeds __TIME__; GCC takes it from here, so CI and local images match.
export SOURCE_DATE_EPOCH=$(git -C "$fw" log -1 --format=%ct)

cmake -G Ninja -S "$fw" -B "$build"
ninja -C "$build" ${JOBS:+-j$JOBS} firmware firmware/portapack-mayhem_OCI.ppfw.tar

# A function linked into another app's region compiles fine and crashes on the device.
ARM_TOOLCHAIN="$(command -v arm-none-eabi-gcc | sed 's/gcc$//')" python3 - "$fw" "$build" <<'PY'
import sys
fw, build = sys.argv[1:]
sys.dont_write_bytecode = True
sys.path.insert(0, f"{fw}/firmware/tools")
import check_external_symbol_placement as check
check.DEFAULT_LD = f"{build}/firmware/application/external/external.ld"
sys.argv = ["check", f"{build}/firmware/application/application.elf"]
sys.exit(check.main())
PY

rm -rf "$out"; mkdir -p "$out/APPS"
cp "$build/firmware/portapack-mayhem-firmware.bin" "$out/"
cp "$build/firmware/portapack-mayhem_OCI.ppfw.tar" "$out/"
cp "$build/hackrf/firmware/hackrf_usb/hackrf_usb.dfu" "$build/hackrf/firmware/hackrf_usb/hackrf_usb.bin" "$out/"
cp "$build"/firmware/application/*.ppma "$build"/firmware/standalone/*/*.ppmp "$out/APPS/"
echo "$VERSION_STRING" > "$out/VERSION"
(cd "$out" && sha256sum *.bin *.dfu *.tar > SHA256SUMS)
echo; echo "version $VERSION_STRING"; ls -l "$out"; echo "$(ls "$out/APPS" | wc -l) SD apps"
