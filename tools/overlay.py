#!/usr/bin/env python3
"""Add apps/* and patches/* to a Mayhem checkout, or remove them again.

The upstream tree stays a pristine submodule. For an external app this script
does the two things Mayhem needs: put the folder in
firmware/application/external/, and register it in external.cmake.
Changes to the firmware itself are git patches in patches/, applied in name order.

  tools/overlay.py apply  [--fw mayhem-firmware]
  tools/overlay.py remove [--fw mayhem-firmware]

LAB_EXTRA=<dir> adds a second set kept elsewhere, for example in a private repo.
Besides apps/ and patches/ it, and this repo, may have:
  common/    headers for firmware/common, for use by both cores
  baseband/  M4 images: sources, and targets.cmake with their DeclareTargets()
"""
import argparse
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
ROOTS = [ROOT] + [Path(p).resolve() for p in [os.environ.get("LAB_EXTRA")] if p]
MANIFEST = ".mayhem-lab"  # in each folder of ours, and listing our files in shared folders
BEGIN, END = "\t#mayhem-lab begin\n", "\t#mayhem-lab end\n"
BASEBAND_ANCHOR = "### GPS L1 C/A Real-Time TX\n"  # among the images that go with apps, not in flash
SECTION = re.compile(r'\.external_app\.app_(\w+)\.application_information')


def strip(text):
    return re.sub(re.escape(BEGIN) + r".*?" + re.escape(END), "", text, flags=re.S)


def insert_into(text, var, lines):
    """Insert lines before the closing parenthesis of set(<var> ...)."""
    m = re.search(r"^set\(" + var + r"\b.*?^\)", text, re.S | re.M)
    if not m:
        sys.exit(f"external.cmake: set({var} ...) not found; upstream layout changed")
    at = m.end() - 1
    return text[:at] + BEGIN + "".join(f"\t{x}\n" for x in lines) + END + text[at:]


def patch(fw, action):
    """Apply or revert patches/*.patch, skipping those already in the wanted state."""
    def git_apply(file, *flags):
        return subprocess.run(["git", "-C", str(fw), "apply", *flags, str(file)], capture_output=True, text=True)

    undo = action == "remove"
    forward, backward = (["-R"], []) if undo else ([], ["-R"])
    files = [f for root in ROOTS for f in sorted((root / "patches").glob("*.patch"))]
    for file in reversed(files) if undo else files:
        if git_apply(file, "--check", *backward).returncode == 0:
            continue
        done = git_apply(file, *forward)
        if done.returncode:
            sys.exit(f"cannot {action} {file.name}; the submodule has other changes or moved:\n{done.stderr}")
        print(f"{action}: {file.name}")


def copy_changed(src, out):
    """Copy only what changed, so an incremental build stays incremental."""
    if not out.exists() or out.read_bytes() != src.read_bytes():
        shutil.copyfile(src, out)


def sync_shared(dest, sources):
    """Make our files in a folder that also has upstream's exactly `sources`."""
    manifest = dest / MANIFEST
    ours = set(manifest.read_text().split()) if manifest.exists() else set()
    for src in sources:
        if (dest / src.name).exists() and src.name not in ours:
            sys.exit(f"{dest / src.name} already exists upstream; rename {src}")
    for name in ours - {p.name for p in sources}:
        (dest / name).unlink(missing_ok=True)
    if sources:
        manifest.write_text("".join(f"{p.name}\n" for p in sources))
        for src in sources:
            copy_changed(src, dest / src.name)
    else:
        manifest.unlink(missing_ok=True)


def baseband(fw, apply):
    """Files for firmware/common and firmware/baseband, and the M4 image targets."""
    files = {"common": [], "baseband": []}
    targets = ""
    for root in ROOTS if apply else []:
        for folder, found in files.items():
            found += sorted(p for p in (root / folder).glob("*") if p.is_file() and p.name != "targets.cmake")
        cmake = root / "baseband/targets.cmake"
        targets += cmake.read_text() if cmake.exists() else ""
    for folder, found in files.items():
        sync_shared(fw / "firmware" / folder, found)

    lists = fw / "firmware/baseband/CMakeLists.txt"
    original = lists.read_text()
    text = strip(original)
    if targets:
        if text.count(BASEBAND_ANCHOR) != 1:
            sys.exit(f"{lists}: {BASEBAND_ANCHOR.strip()} not found; upstream layout changed")
        text = text.replace(BASEBAND_ANCHOR, BEGIN + targets + END + BASEBAND_ANCHOR)
    if text != original:
        lists.write_text(text)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("action", choices=("apply", "remove"))
    ap.add_argument("--fw", type=Path, default=ROOT / "mayhem-firmware")
    args = ap.parse_args()

    ext = args.fw / "firmware/application/external"
    cmake = ext / "external.cmake"
    if not cmake.exists():
        sys.exit(f"{cmake} not found. Run: git submodule update --init --recursive")

    patch(args.fw, args.action)
    baseband(args.fw, args.action == "apply")
    original = cmake.read_text()
    text = strip(original)
    sources, names = [], []
    apps = {}
    for root in ROOTS if args.action == "apply" else []:
        for main_cpp in sorted((root / "apps").glob("*/main.cpp")):
            if main_cpp.parent.name in apps:
                sys.exit(f"two apps are called {main_cpp.parent.name}")
            apps[main_cpp.parent.name] = main_cpp.parent
    for marker in ext.glob(f"*/{MANIFEST}"):
        if marker.parent.name not in apps:
            shutil.rmtree(marker.parent)
    for name, app in apps.items():
        dest = ext / name
        marker = dest / MANIFEST
        if dest.exists() and not marker.exists():
            sys.exit(f"{dest} already exists upstream; rename {app}")
        dest.mkdir(exist_ok=True)
        marker.touch()
        wanted = {p.name for p in app.iterdir() if p.is_file()} | {marker.name}
        for old in dest.iterdir():
            if old.name not in wanted:
                old.unlink()
        for src in app.iterdir():
            if src.is_file():
                copy_changed(src, dest / src.name)
        sources += [f"external/{name}/{p.name}" for p in sorted(app.glob("*.cpp"))]
        names.append(SECTION.search((app / "main.cpp").read_text()).group(1))

    if args.action == "apply":
        text = insert_into(text, "EXTCPPSRC", sources)
        text = insert_into(text, "EXTAPPLIST", names)
    if text != original:
        cmake.write_text(text)
    print(f"{args.action}: {', '.join(names) or 'done'}")


if __name__ == "__main__":
    main()
