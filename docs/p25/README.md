> **P25 apps for PortaPack Mayhem**<br>
> **TEST VERSION 1 // RECEIVE ONLY**<br>
> Experimental software

# P25 Voice and P25 Trunk

[![For Mayhem v3.0.0](https://img.shields.io/badge/for-Mayhem_v3.0.0-2b5797?style=for-the-badge)](https://github.com/portapack-mayhem/mayhem-firmware/releases/tag/v3.0.0)
[![Hardware: HackRF One with PortaPack H1, H2 or H4](https://img.shields.io/badge/hardware-HackRF_One_%2B_PortaPack_H1_%7C_H2_%7C_H4-555?style=for-the-badge)](GETTING_STARTED.md)
[![Mode: P25 Phase 1](https://img.shields.io/badge/mode-P25_Phase_1-e67e22?style=for-the-badge)](#what-they-do)
[![Receive only](https://img.shields.io/badge/radio-receive_only-2e8b57?style=for-the-badge)](LEGAL.md)
[![License: GPL-2.0-or-later](https://img.shields.io/badge/license-GPL--2.0--or--later-c0392b?style=for-the-badge)](#license)

Two apps that play **P25 Phase 1** voice on a HackRF One with a PortaPack, with no computer attached. They run from
the SD card: nothing is flashed, and deleting the files removes them.

| App | Use it for |
| --- | --- |
| **[P25 Voice](../../apps/p25_voice/README.md)** | One frequency: a conventional channel, a repeater, your own radios. Can use your own keys. |
| **[P25 Trunk](../../apps/p25_trunk/README.md)** | A trunked system: listens to its control channel and follows the calls. Clear calls only. |

> [!WARNING]
> **Listen only to what you are authorized to receive.** The rules differ between countries and states, and passing on
> what you hear can be restricted even where listening is not. The author is not a lawyer and this is not legal
> advice: read **[LEGAL.md](LEGAL.md)** first.

## Start here

| You want to | Read |
| --- | --- |
| Put the apps on the SD card and hear a first call | **[GETTING_STARTED.md](GETTING_STARTED.md)** |
| Use P25 Voice: the screen, signal quality, your own keys | **[P25 Voice](../../apps/p25_voice/README.md)** |
| Use P25 Trunk: finding a system, Hold and Skip | **[P25 Trunk](../../apps/p25_trunk/README.md)** |
| Know what to test and how to report it | **[TESTING.md](TESTING.md)** |
| Understand the legal limits (US) | **[LEGAL.md](LEGAL.md)** |

## What they do

| | P25 Voice | P25 Trunk |
| --- | --- | --- |
| Clear Phase 1 voice | Yes | Yes |
| Simulcast systems | Yes | Yes |
| Shows talkgroup and calling radio | Yes | Yes |
| Follows trunked calls | No | Yes, one at a time |
| Encrypted calls | With your own key: AES-256, AES-128, RC4 (ADP) | Left out in test version 1. The newest source can use your own keys |
| Phase 2 (TDMA) | No | No |
| DES | No | No |
| Transmit | No | No |

## Status

This is a first test version. What has been checked, and how:

| | On the air | In simulation |
| --- | --- | --- |
| Clear calls | Yes: one trunked system, many calls, clean sound | Yes |
| Following calls on a trunked system | Yes: one system | Yes |
| Weak signals, tuning errors, simulcast | Not measured | Yes |
| Decryption with your own keys | **Not yet with this version's decoder** | Yes |
| Hold and Skip | **Not yet** | Yes |

The air tests ran in P25 Trunk, on one HackRF One with a PortaPack H2, with the same source built for another Mayhem
version. P25 Voice uses the same receiver and decoder; it starts and runs there, but **this version of it has not
played a live call yet**. **The files for v3.0.0 have not run on a device yet**; the firmware they were built with is identical, byte for byte, to
the released one.

## License

Free software under the GNU General Public License, version 2 or later, without any warranty (`LICENSE.txt`). You may
pass it on under the same terms, with its source: `p25-source.zip` is included, with how to build it.

The speech decoder uses tables from [mbelib](https://github.com/szechyjs/mbelib) (ISC license,
`LICENSE-mbelib.txt`). The apps are built on
[PortaPack Mayhem](https://github.com/portapack-mayhem/mayhem-firmware), by its many contributors.
