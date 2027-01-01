> **P25 apps for PortaPack Mayhem**<br>
> **TEST VERSION 2 // RECEIVE ONLY**

# Getting started: from the zip file to a first call

This guide puts the P25 apps on your PortaPack and gets you to a first call. It assumes you have
used Mayhem before. It does not assume you know P25.

## Contents

1. [What you need](#1-what-you-need)
2. [Check your Mayhem version](#2-check-your-mayhem-version)
3. [Copy the apps](#3-copy-the-apps)
4. [Which app](#4-which-app)
5. [Hear a first call](#5-hear-a-first-call)
6. [Set the gain](#6-set-the-gain)
7. [Update or remove](#7-update-or-remove)
8. [Troubleshooting](#8-troubleshooting)

---

## 1. What you need

- **A HackRF One with a PortaPack H1, H2 or H4.** Not a HackRF Pro or a PortaRF: those need builds of their own.
- **An SD card** in the PortaPack.
- **Mayhem v3.0.0**, the stable release.
- **An antenna** for the band you want to hear.
- **A P25 signal**: your own radios, a local repeater, or a trunked system you may listen to.

## 2. Check your Mayhem version

> [!IMPORTANT]
> The apps work with **v3.0.0 only**, not with a nightly or any other version. On any other version they do not
> appear in the menu.

If you have another version, install v3.0.0 first, including its SD card files:
[Mayhem v3.0.0](https://github.com/portapack-mayhem/mayhem-firmware/releases/tag/v3.0.0).

## 3. Copy the apps

1. Unpack the zip file on your computer.
2. Copy the `.ppma` file out of each folder in `apps` (`p25_voice`, `p25_trunk`, `p25_trunk2`, `p25_p2_keyed`), or of those you want, into the **`APPS`** folder of the SD card.
3. Put the card back and **restart the PortaPack**.
4. Open **Receive**. The apps are in the list.

## 4. Which app

| What you want to hear | App | Tune to |
| --- | --- | --- |
| Your own radios, a repeater, a conventional channel | P25 Voice | The channel |
| A trunked system with Phase 1 calls, also encrypted ones with your keys | P25 Trunk | Its **control channel** |
| A trunked system that has Phase 2 calls, clear ones | P25 Trunk 2 | Its control channel |
| Phase 2 calls that are encrypted, with your keys | P25 P2 Keyed | Its control channel |
| One voice channel of a trunked system | P25 Voice | That voice channel |

Databases such as [RadioReference](https://www.radioreference.com) list the systems in the US and Canada, with their
control channels. If you do not know the phase, start with P25 Trunk: when it shows `Not 4660: Phase 2`, the system
has such calls, and P25 Trunk 2 plays them too.

## 5. Hear a first call

**With P25 Voice:** enter the frequency and wait for someone to talk. The network access code (NAC) appears, then the
talkgroup, the calling radio and **PLAYING**.

**With a trunking app:** enter a control channel. Within a few seconds the line under the signal meter shows **NAC**,
**System** and **waiting**. From then on it goes to each call by itself. If you do not know the control channel, press
**Search**: see [P25 Trunk](../../apps/p25_trunk/README.md#find-a-system).

The volume is at the upper right of all the apps.

## 6. Set the gain

| Setting | Range | Start with |
| --- | --- | --- |
| AMP | 0 or 1 | 0 (off) |
| LNA | 0 to 40 | 24 |
| VGA | 0 to 62 | 20 |

Then watch **Err** during a call. It is the share of voice bits that arrived wrong:

| Err | What you hear |
| --- | --- |
| Up to about 3 % | Clear speech |
| Above about 6 % | Rough speech |
| From about 9 % | Gaps: the worst parts are muted |

- **Weak signal:** raise LNA first, then VGA. Turn AMP on last.
- **Strong signal with a high Err:** the receiver is probably overloaded. Turn AMP off and *lower* LNA and VGA.

## 7. Update or remove

To update, replace the `.ppma` files and restart. To remove an app, delete its file. The firmware is never changed.
Updating Mayhem itself makes the apps disappear from the menu until there is a version of them for it.

## 8. Troubleshooting

| What you see | What to do |
| --- | --- |
| The apps are not in the menu | Check that the firmware is exactly v3.0.0, the files are in `APPS`, and you restarted |
| `Waiting for P25` and nothing else | Check the frequency; raise the gain; make sure the signal is P25 Phase 1 |
| `Not 4660: Phase 2`, or `Phase 1` | That call needs [another of the apps](#4-which-app) |
| `No control channel here` | The frequency is not a control channel, or too weak; try **Search** |
| A call is shown, but `muted` | It is encrypted and you do not have its key |
| `VOICE`, but no sound yet | The app is still waiting for the start of the speech; it takes up to a third of a second |
| `PLAYING`, but no sound | Raise the volume; check that headphones are not plugged in |
| Sound is rough or has gaps | See [Set the gain](#6-set-the-gain); move the antenna |
| `DVKEYS.TXT: error in line 3` | Correct that line: see [Your own keys](../../apps/p25_voice/README.md#your-own-keys) |
| Anything else | [Report it](TESTING.md) |
