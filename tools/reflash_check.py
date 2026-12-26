#!/usr/bin/env python3
"""Can the new .ppma be copied to the SD card, or is a reflash needed?

A .ppma calls straight into fixed addresses in the firmware it was linked with.
The loader only compares a version hash, so an app linked against a different
image with the same version string would load and then crash. This compares the
firmware you flashed with the one the app was just linked against.

  tools/reflash_check.py record   after flashing out/portapack-mayhem-firmware.bin
  tools/reflash_check.py check    after a rebuild: exit 0 = copy only, 1 = reflash
"""
import hashlib
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
FIRMWARE = ROOT / "out/portapack-mayhem-firmware.bin"
LOCK = ROOT / "flashed.sha256"


def main():
    if len(sys.argv) != 2 or sys.argv[1] not in ("record", "check"):
        sys.exit(__doc__)
    digest = hashlib.sha256(FIRMWARE.read_bytes()).hexdigest()
    if sys.argv[1] == "record":
        LOCK.write_text(digest + "\n")
        print("recorded", digest)
        return
    if not LOCK.exists():
        sys.exit("no flashed.sha256 yet: flash the firmware, then run `record`")
    if LOCK.read_text().strip() == digest:
        print("firmware unchanged: copying the .ppma is enough")
        return
    print("firmware CHANGED: flash it and update all SD apps, not just the .ppma")
    sys.exit(1)


if __name__ == "__main__":
    main()
