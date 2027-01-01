> **P25 apps for PortaPack Mayhem**<br>
> **TEST VERSION 2 // RECEIVE ONLY**<br>
> Experimental software

# P25 apps

[![For Mayhem v3.0.0](https://img.shields.io/badge/for-Mayhem_v3.0.0-2b5797?style=for-the-badge)](https://github.com/portapack-mayhem/mayhem-firmware/releases/tag/v3.0.0)
[![Hardware: HackRF One with PortaPack H1, H2 or H4](https://img.shields.io/badge/hardware-HackRF_One_%2B_PortaPack_H1_%7C_H2_%7C_H4-555?style=for-the-badge)](GETTING_STARTED.md)
[![Mode: P25 Phase 1 and 2](https://img.shields.io/badge/mode-P25_Phase_1_%7C_2-e67e22?style=for-the-badge)](#what-they-do)
[![Receive only](https://img.shields.io/badge/radio-receive_only-2e8b57?style=for-the-badge)](LEGAL.md)
[![License: GPL-2.0-or-later](https://img.shields.io/badge/license-GPL--2.0--or--later-c0392b?style=for-the-badge)](#license)

Four apps that play **P25** voice on a HackRF One with a PortaPack, with no computer attached. They run from
the SD card: nothing is flashed, and deleting the files removes them.

| App | Use it for |
| --- | --- |
| **[P25 Voice](../../apps/p25_voice/README.md)** | One frequency: a conventional channel, a repeater, your own radios. Can use your own keys. |
| **[P25 Trunk](../../apps/p25_trunk/README.md)** | A trunked system: listens to its control channel and follows the Phase 1 calls. Can use your own keys. |
| **[P25 Trunk 2](../../apps/p25_trunk2/README.md)** | The same for Phase 1 and Phase 2 (TDMA) calls, clear ones only. |
| **[P25 P2 Keyed](../../apps/p25_p2_keyed/README.md)** | The same for Phase 2 calls only. Can use your own keys. |

The trunking apps are three because an app has only 40 KB, in which both phases and the keys do not fit together.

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
| Hear Phase 2 calls | **[P25 Trunk 2](../../apps/p25_trunk2/README.md)**, **[P25 P2 Keyed](../../apps/p25_p2_keyed/README.md)** |
| Know what to test and how to report it | **[TESTING.md](TESTING.md)** |
| Understand the legal limits (US) | **[LEGAL.md](LEGAL.md)** |

## What they do

| | P25 Voice | P25 Trunk | P25 Trunk 2 | P25 P2 Keyed |
| --- | --- | --- | --- | --- |
| Follows trunked calls | No | One at a time | One at a time | One at a time |
| Phase 1 calls | Yes | Yes | Yes | No |
| Phase 2 (TDMA) calls | No | No | Yes | Yes |
| Encrypted calls, with your own key | Yes | Yes | No | Yes |

The keys can be AES-256, AES-128 and RC4 (ADP), not DES. All four show the talkgroup and the calling radio, and receive simulcast systems.
None of them transmits.

## Status

Test version 2 is new: **P25 Trunk 2, P25 P2 Keyed, and keys in P25 Trunk**. What has been checked, and how:

| | On the air | In simulation |
| --- | --- | --- |
| Clear Phase 1 calls | Yes: one trunked system, many calls, clean sound | Yes |
| Following calls on a trunked system | Yes: one system | Yes |
| Phase 2 calls | **Not yet** | Yes |
| Weak signals, tuning errors, simulcast | Not measured | Yes |
| Decryption with your own keys | **Not yet with this decoder** | Yes |
| Hold and Skip | **Not yet** | Yes |

The air tests ran in P25 Trunk as it was in test version 1, on one HackRF One with a PortaPack H2, with the same source built for another Mayhem
version. P25 Voice uses the same receiver and decoder, but **has not played a live call with them yet**. In simulation, DSD-FME, a receiver
made by others, decrypts the same Phase 1 and Phase 2 test signals with the same keys. **The files for v3.0.0 have not run on a device yet**; the firmware they were built with is identical, byte for byte, to
the released one.

## License

Free software under the GNU General Public License, version 2 or later, without any warranty (`LICENSE.txt`). You may
pass it on under the same terms, with its source: `p25-source.zip` is included, with how to build it.

The speech decoder uses tables from [mbelib](https://github.com/szechyjs/mbelib) (ISC license,
`LICENSE-mbelib.txt`). The apps are built on
[PortaPack Mayhem](https://github.com/portapack-mayhem/mayhem-firmware), by its many contributors.
