# HackRF + PortaPack H2 lab

Custom [Mayhem](https://github.com/portapack-mayhem/mayhem-firmware) apps and offline signal tooling for a HackRF One with a PortaPack H2. Everything here builds and tests without the device.

![Bench Meter running on Linux](docs/img/bench-meter-pc.png)

| Path | What it is |
|---|---|
| `apps/bench_meter/` | Bench Meter: receive-only channel power meter with CSV logging, an SD-card app |
| `host-ui/` | Runs an app's real GUI natively on Linux, interactively or from a script |
| `iq/` | Generates, converts and checks I/Q files; GNU Radio receiver |
| `patches/` | Our changes to the firmware itself, applied to the submodule by the build |
| `mayhem-firmware/` | Upstream, pinned as a submodule |
| `tools/` | Toolchain, firmware build, SD card, reflash check |
| [`docs/DAY_ONE.md`](docs/DAY_ONE.md) | What to do when the hardware arrives |
| [`docs/DIAL.md`](docs/DIAL.md) | What the dial does, and how to check it on the device |
| [`docs/APPS.md`](docs/APPS.md) | How a Mayhem app works, using Bench Meter as the example |

## Setup (Ubuntu 24.04 or Debian)

```sh
git clone --recurse-submodules https://github.com/yung-megafone/HackRF && cd HackRF
sudo apt install cmake ninja-build dfu-util lz4 python3-yaml \
    g++-multilib python3-tk gnuradio python3-scipy python3-pytest \
    hackrf python3-soapysdr soapysdr-module-hackrf
tools/get_toolchain.sh        # ARM GCC 9.2.1, the version upstream requires
```

## Build

```sh
tools/build.sh                # firmware + all SD apps, in out/ (about 10 min on 2 cores)
tools/build.sh --baseline     # upstream only, in out-baseline/
```

The image is `out/portapack-mayhem-firmware.bin`. Older guides call it `portapack-h1_h2-mayhem.bin`; upstream renamed it.

CI builds the same thing on every push. The firmware image and apps are byte-identical to a local build of the same commit, so its `firmware-and-apps` artifact can be mixed with yours.

## Work on an app without the device

```sh
make -C host-ui run           # interactive window with a simulated signal level
make -C host-ui test          # scripted GUI tests
```

## Work on signals without the device

```sh
cd iq
python3 -m labiq gen dmr --colour-code 1 --freq 440.5e6 --out /tmp/dmr
python3 -m labiq info /tmp/dmr.C16
python3 flowgraphs/rx_nfm.py --discriminator --file /tmp/dmr.C16 --out /tmp/dmr.wav
python3 -m pytest
```

See [`iq/README.md`](iq/README.md) for converting SABLE output.

## Updating Mayhem

```sh
git -C mayhem-firmware fetch origin && git -C mayhem-firmware checkout <commit>
git -C mayhem-firmware submodule update --init --recursive
tools/build.sh && git add mayhem-firmware
```

`tools/overlay.py` copies `apps/*` into the submodule and applies `patches/*.patch` while building. `.gitmodules` hides that from `git status`. Run `tools/overlay.py remove` before changing the submodule commit.

## Changing the firmware itself

Commit on a branch of the submodule in its own worktree, then export the commit as a patch:

```sh
git -C mayhem-firmware worktree add ../../mayhem-dial -b dial-remap d2be3bcf
git -C ../mayhem-dial am "$PWD"/patches/*.patch     # then edit and commit --amend
git -C ../mayhem-dial format-patch -1 --stdout --no-signature --zero-commit > patches/0001-hold-select-to-power-off.patch
```

Run `tools/overlay.py remove` before replacing a patch, so that the old version is taken out first.

GPL-2.0-or-later, like the firmware it links with.
