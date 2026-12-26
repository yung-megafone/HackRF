#!/usr/bin/env python3
"""Copy apps/* into a Mayhem checkout as external apps, or remove them again.

The upstream tree stays a pristine submodule. This script does the two things
Mayhem needs for an external app: put the folder in
firmware/application/external/, and register it in external.cmake.

  tools/overlay.py apply  [--fw mayhem-firmware]
  tools/overlay.py remove [--fw mayhem-firmware]
"""
import argparse
import re
import shutil
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
BEGIN, END = "\t#mayhem-lab begin\n", "\t#mayhem-lab end\n"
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


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("action", choices=("apply", "remove"))
    ap.add_argument("--fw", type=Path, default=ROOT / "mayhem-firmware")
    args = ap.parse_args()

    ext = args.fw / "firmware/application/external"
    cmake = ext / "external.cmake"
    if not cmake.exists():
        sys.exit(f"{cmake} not found. Run: git submodule update --init --recursive")

    original = cmake.read_text()
    text = strip(original)
    sources, names = [], []
    for app in sorted(p for p in (ROOT / "apps").iterdir() if (p / "main.cpp").exists()):
        dest = ext / app.name
        marker = dest / ".mayhem-lab"
        if dest.exists() and not marker.exists():
            sys.exit(f"{dest} already exists upstream; rename apps/{app.name}")
        if args.action == "remove":
            shutil.rmtree(dest, ignore_errors=True)
            continue
        # Copy only what changed, so an incremental build stays incremental.
        dest.mkdir(exist_ok=True)
        marker.touch()
        wanted = {p.name for p in app.iterdir() if p.is_file()} | {marker.name}
        for old in dest.iterdir():
            if old.name not in wanted:
                old.unlink()
        for src in app.iterdir():
            if src.is_file():
                out = dest / src.name
                if not out.exists() or out.read_bytes() != src.read_bytes():
                    shutil.copyfile(src, out)
        sources += [f"external/{app.name}/{p.name}" for p in sorted(app.glob("*.cpp"))]
        names.append(SECTION.search((app / "main.cpp").read_text()).group(1))

    if args.action == "apply":
        text = insert_into(text, "EXTCPPSRC", sources)
        text = insert_into(text, "EXTAPPLIST", names)
    if text != original:
        cmake.write_text(text)
    print(f"{args.action}: {', '.join(names) or 'done'}")


if __name__ == "__main__":
    main()
