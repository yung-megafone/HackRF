#!/usr/bin/env python3
"""Package the P25 apps for testers who run the official Mayhem v3.0.0.

  release/build.py            makes release/out/p25-test-N.zip

It builds from the source that goes into the package, so that is complete, and in the official build's environment: same
compiler, folder and time. The firmware from that build must be the released one, byte for byte. Only then are the addresses
at which the app calls it right.
Needs bwrap, lz4, gh and the toolchain of the HackRF repo.

Copyright (C) 2026 yung-megafone
SPDX-License-Identifier: GPL-2.0-or-later
"""
import os
import re
import shutil
import subprocess
import sys
import zipfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO = HERE.parent
WORK, OUT = HERE / "build", HERE / "out"
VERSION, COMMIT = "v3.0.0", "93e59c888f745a93899343cf7fc4784e124113f3"
BUILD_TIME = "1798045426"  # the official build's, which the firmware contains
APPS = ["p25_voice", "p25_trunk", "p25_trunk2", "p25_p2_keyed"]
IMAGES = ["p25_voice", "p25_trunk2", "p25_p2_keyed"]  # for the radio processor; P25 Trunk has that of P25 Voice
START = [f"apps/{a}/{f}.cpp" for a in APPS for f in ("main", f"ui_{a}")] + [f"baseband/proc_{i}.cpp" for i in IMAGES]


def run(*args, **kw):
    return subprocess.run([str(a) for a in args], check=True, **kw)


def needed():
    """The apps' files and those of ours that they include."""
    todo, found = [REPO / p for p in START], []
    while todo:
        file = todo.pop()
        if file in found:
            continue
        found.append(file)
        for name in re.findall(r'^\s*#include "([^"]+)"', file.read_text(), re.M):
            todo += [p for p in (file.parent / name, REPO / "common" / name, REPO / "baseband" / name) if p.exists()][:1]
    return sorted(p.relative_to(REPO) for p in found)


def make_source(stage):
    shutil.rmtree(stage, ignore_errors=True)
    files = needed()
    for file in files:
        if re.search(r"clause 4|commercial purposes|p25-core|dmr-vocoder|OpenDMR|Junqiang", (REPO / file).read_text()):
            sys.exit(f"{file} names code that must not be passed on")
        (stage / file).parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(REPO / file, stage / file)
    # Without the images of our other apps.
    targets = (REPO / "baseband/targets.cmake").read_text()
    for block, image in re.findall(r"(set\(MODE_CPPSRC\n[^)]*\)\nDeclareTargets\(\w+ (\w+)[^)]*\)\n)", targets):
        if image not in IMAGES:
            targets = re.sub(rf"target_\w+\(baseband_{image}\.elf [^)]*\)\n", "", targets.replace(block, ""))
    if set(re.findall(r"DeclareTargets\(\w+ (\w+)", targets)) != set(IMAGES):
        sys.exit("baseband/targets.cmake has changed")
    (stage / "baseband/targets.cmake").write_text(targets)
    (stage / "tools").mkdir()
    shutil.copyfile(REPO / "tools/overlay.py", stage / "tools/overlay.py")
    shutil.copyfile(HERE / "BUILDING.txt", stage / "BUILDING.txt")
    licences(stage)
    return files


def licences(folder):
    shutil.copyfile(WORK / "fw/LICENSE.GPL-2.0-or-later", folder / "LICENSE.txt")
    text = (REPO / "common/imbe_tables.inc").read_text().split("*/")[0].split("\n")[2:]
    (folder / "LICENSE-mbelib.txt").write_text("mbelib, https://github.com/szechyjs/mbelib\n\n"
                                               + "\n".join(re.sub(r"^ \* ?", "", x) for x in text).strip() + "\n")


def documents(package, version):
    """The same places as in this repo, but the overview comes first. Stops at a link that leads nowhere."""
    files = [f"docs/p25/{n}.md" for n in ("README", "GETTING_STARTED", "TESTING", "LEGAL")] + [f"apps/{a}/README.md" for a in APPS]
    for file in files:
        text = (REPO / file).read_text()
        if f"TEST VERSION {version} " not in text or re.search(r"\btest (?!%s\b)\d" % version, text):
            sys.exit(f"{file} is not about test version {version}")
        target = package / file
        if file == "docs/p25/README.md":
            target = package / "README.md"
            text = re.sub(r"\]\((?=[A-Z_]+\.md)", "](docs/p25/", text).replace("](../../", "](")
        text = text.replace("](../../docs/p25/README.md", "](../../README.md")
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_text(text)
    for app in APPS:
        shutil.copytree(REPO / "apps" / app / "img", package / "apps" / app / "img")
    for file in package.rglob("*.md"):
        text = file.read_text()
        for link in re.findall(r'\]\(([^)\s]+)\)|src="([^"]+)"', text):
            link = "".join(link)
            if link.startswith("http"):
                continue
            path, _, part = link.partition("#")
            to = file.parent / path if path else file
            if not to.exists():
                sys.exit(f"{file}: nothing at {link}")
            heads = [re.sub(r"[^\w\- ]", "", h.lower()).replace(" ", "-") for h in re.findall(r"^#+ (.+)$", to.read_text(), re.M)] if part else []
            if part and part not in heads:
                sys.exit(f"{file}: no heading for {link}")


def get_firmware():
    fw = WORK / "fw"
    if not fw.exists():
        WORK.mkdir(exist_ok=True)
        run("git", "clone", "-q", "--recurse-submodules", "--branch", VERSION,
            "https://github.com/portapack-mayhem/mayhem-firmware", fw)
    if subprocess.check_output(["git", "-C", fw, "rev-parse", "HEAD"], text=True).strip() != COMMIT:
        sys.exit(f"{fw} is not {VERSION}")
    official = WORK / "official"
    if not official.exists():
        run("gh", "release", "download", VERSION, "-R", "portapack-mayhem/mayhem-firmware", "-p", f"FIRMWARE_mayhem_{VERSION}.zip",
            "-D", official)
    with zipfile.ZipFile(official / f"FIRMWARE_mayhem_{VERSION}.zip") as z:
        return z.read("firmware/firmware_hackrf.bin")


def main():
    official = get_firmware()
    stage = WORK / "p25-source"
    files = make_source(stage)
    fw, build = WORK / "fw", WORK / "fw-build"
    run(sys.executable, stage / "tools/overlay.py", "apply", "--fw", fw, env={k: v for k, v in os.environ.items() if k != "LAB_EXTRA"})
    build.mkdir(exist_ok=True)
    with open(WORK / "build.log", "w") as log:
        done = subprocess.run(
            ["bwrap", "--tmpfs", "/", "--ro-bind", "/usr", "/usr", "--symlink", "usr/bin", "/bin", "--symlink", "usr/lib", "/lib",
             "--symlink", "usr/lib64", "/lib64", "--symlink", "usr/bin", "/sbin", "--ro-bind", "/etc", "/etc",
             "--ro-bind", REPO / "toolchain", "/toolchain", "--proc", "/proc", "--dev", "/dev", "--tmpfs", "/tmp",
             "--bind", fw, "/havoc", "--bind", build, "/havoc/build", "--chdir", "/havoc/build",
             "--setenv", "PATH", "/toolchain/bin:/usr/bin", "--setenv", "VERSION_STRING", VERSION,
             "--setenv", "SOURCE_DATE_EPOCH", BUILD_TIME,
             "bash", "-c", f"cmake -G 'Unix Makefiles' .. && make -j{os.cpu_count()} firmware"],
            stdout=log, stderr=subprocess.STDOUT)
    if done.returncode:
        sys.exit(f"the build failed: see {WORK / 'build.log'}")
    if (build / "firmware/portapack-mayhem-firmware.bin").read_bytes() != official:
        sys.exit("the firmware is not the released one: the app would crash on it")
    print(f"firmware identical to the released {VERSION}")

    version = re.search(r'kP25Release = "test (\d+)"', (REPO / "common/p25_release.hpp").read_text()).group(1)
    name = f"p25-test-{version}"
    package = WORK / name
    shutil.rmtree(package, ignore_errors=True)
    package.mkdir()
    for app in APPS:
        (package / "apps" / app).mkdir(parents=True)
        shutil.copyfile(build / f"firmware/application/{app}.ppma", package / "apps" / app / f"{app}.ppma")
    documents(package, version)
    for theme in ([], ["--dark"]):
        out = package / f"P25-Manual{'-dark' if theme else ''}.pdf"
        run(sys.executable, HERE / "make_manual.py", "--out", out, *theme, stderr=subprocess.DEVNULL)
    licences(package)
    OUT.mkdir(exist_ok=True)
    pack(stage, package / "p25-source.zip")
    pack(package, OUT / f"{name}.zip")
    print(*files, sep="\n")
    print(OUT / f"{name}.zip")


def pack(folder, target):
    """The same bytes each time, without this computer's times and users."""
    with zipfile.ZipFile(target, "w", zipfile.ZIP_DEFLATED) as z:
        for file in sorted(p for p in folder.rglob("*") if p.is_file() and "__pycache__" not in p.parts):
            info = zipfile.ZipInfo(f"{folder.name}/{file.relative_to(folder)}", (2027, 1, 1, 0, 0, 0))
            info.external_attr = 0o644 << 16
            info.compress_type = zipfile.ZIP_DEFLATED
            z.writestr(info, file.read_bytes())


if __name__ == "__main__":
    main()
