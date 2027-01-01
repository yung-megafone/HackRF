# HackRF + PortaPack H2 lab

Custom [Mayhem](https://github.com/portapack-mayhem/mayhem-firmware) apps and offline signal tooling for a HackRF One with a PortaPack H2. Everything here builds and tests without the device.

**Want to hear P25 on your PortaPack?** Get the four P25 apps for Mayhem v3.0.0 from [Releases](https://github.com/yung-megafone/HackRF/releases) and read [the guide](docs/p25/README.md). They are experimental.

![Bench Meter running on Linux](docs/img/bench-meter-pc.png)

| Path | What it is |
|---|---|
| `apps/bench_meter/` | Bench Meter: receive-only channel power meter with CSV logging, an SD-card app |
| [`apps/p25_voice/`](apps/p25_voice/README.md) | P25 Voice: plays P25 Phase 1 calls on one channel, also encrypted ones with your own keys |
| [`apps/p25_trunk/`](apps/p25_trunk/README.md) | P25 Trunk: follows the calls of a P25 trunked system, also encrypted ones with your own keys |
| [`apps/p25_trunk2/`](apps/p25_trunk2/README.md) | P25 Trunk 2: the same without keys, for systems that also have Phase 2 (TDMA) calls. Not yet confirmed on the air |
| [`apps/p25_p2_keyed/`](apps/p25_p2_keyed/README.md) | P25 P2 Keyed: follows only the Phase 2 calls, also encrypted ones with your own keys. Not yet confirmed on the air |
| [`apps/m17_voice/`](apps/m17_voice/README.md) | M17 Voice: plays clear M17 calls. Not yet tried on the device |
| [`apps/nxdn_voice/`](apps/nxdn_voice/README.md) | NXDN Voice: plays clear NXDN calls. Not yet confirmed on the air |
| [`apps/dmr_voice/`](apps/dmr_voice/README.md) | DMR Voice: plays DMR calls, also encrypted ones with your own keys. Not yet confirmed on the air |
| [`apps/wtf/`](apps/wtf/README.md) | WTF, What The Flock: listens for Wi-Fi and Bluetooth signatures of Flock Safety cameras. Finds a test beacon; not tested against a real camera |
| `common/`, `baseband/` | Receivers and speech decoders of the voice apps, and their images for the radio processor |
| `tests/` | PC tests of the voice apps and WTF: whole calls and frames as I/Q |
| `release/` | Packages the P25 apps for the official Mayhem v3.0.0, with their manual |
| `host-ui/` | Runs an app's real GUI natively on Linux, interactively or from a script |
| `iq/` | Generates, converts and checks I/Q files; GNU Radio receiver |
| `patches/` | Our changes to the firmware itself, applied to the submodule by the build |
| `mayhem-firmware/` | Upstream, pinned as a submodule |
| `tools/` | Toolchain, firmware build, SD card, reflash check |
| [`docs/DAY_ONE.md`](docs/DAY_ONE.md) | What to do when the hardware arrives |
| [`docs/DIAL.md`](docs/DIAL.md) | What the dial does, and why the double press cannot be changed |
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

## Voice apps

```sh
make -C tests                 # PC tests; also compares with dsd-fme and codec2 if installed
release/build.py              # release/out/p25-test-N.zip, for the official Mayhem v3.0.0
```

| Where | What |
|---|---|
| `common/p25_linear_rx.hpp`, `dv_fsk4_rx.hpp` (DMR), `m17_rx.hpp`, `nxdn_rx.hpp` | I/Q or discriminator samples to symbols; P25's copes with simulcast |
| `common/p25_air.hpp`, `p25_voice.hpp`, `dmr_voice.hpp`, `m17_voice.hpp`, `nxdn_voice.hpp` | framing and error correction, call details |
| `common/dmr_air.hpp` | DMR bursts: fields and error correction, from the ETSI standard |
| `common/imbe_decoder.hpp`, `codec2_dec.c` | speech decoders of P25 and M17 |
| `common/ambe_decoder.hpp`, `ambe_encoder.hpp` | AMBE+2, the codec of NXDN and DMR; the encoder is for the tests |
| `common/p25_trunk.hpp` | follows a trunked system |
| `common/dv_keys.hpp`, `dv_keystream.hpp` | your own keys, and how they get to the radio processor |
| `baseband/voice_processor.hpp` | what the radio images share |

`release/build.py` builds v3.0.0 in the official build's environment (needs `bwrap`, `gh`, and PySide6 and `markdown` for Python) and stops unless the firmware is the released one, byte for byte: an app calls the firmware at fixed addresses. For a new test version raise the number in `common/p25_release.hpp` and the documents, and add to the history in `release/make_manual.py`. Those apps do not show up on a firmware built here, and the other way round.

`tests/p25_signals.npz` holds recorded transmissions of `tests/speech.wav`, which was made with espeak-ng.

## WTF

`common/flock_rx.hpp` receives Wi-Fi and Bluetooth LE announcements, `flock_match.hpp` holds the signatures, and `flock_tracker.hpp` picks the channels and keeps the list. `tests/test_wtf.py` tests them, and the screen if `make -C host-ui APP=wtf` built it.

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
git -C mayhem-firmware worktree add ../../mayhem-work -b my-change d2be3bcf
# edit and commit in ../mayhem-work, then:
git -C ../mayhem-work format-patch -1 --stdout --no-signature --zero-commit > patches/0001-my-change.patch
```

Run `tools/overlay.py remove` before replacing a patch, so that the old version is taken out first.

GPL-2.0-or-later, like the firmware it links with. `common/codec2_dec.*` is LGPL-2.1, after [codec2](https://github.com/drowe67/codec2) ([licence](licenses/codec2.txt)); `common/imbe_tables.inc` and `ambe_tables.inc` are from [mbelib](https://github.com/szechyjs/mbelib), ISC licence; `release/make_manual.py` is MIT. IMBE and AMBE+2 are technology of Digital Voice Systems, Inc.: see the [legal notes](docs/p25/LEGAL.md).
