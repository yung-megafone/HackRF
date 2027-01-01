# WTF: What The Flock

Listens for the **Wi-Fi and Bluetooth signatures of Flock Safety cameras** and their parts, and helps to find where a signal comes from.
Receive only: it sends nothing and connects to nothing. It is a remake of
[What-The-Flock](https://github.com/yung-megafone/What-The-Flock) for the PortaPack, which has one receiver where an ESP32 has a ready-made radio.

> [!IMPORTANT]
> **Never tested against a real camera.** On the device it finds the `WTF-LAB-01` test beacon; the rest passes its tests on the PC. A hit is a
> hint, not proof, and silence does not mean that there is no camera.

<img src="img/found.png" width="240" alt="WTF showing a likely detection, with the list of devices below">

## Using it

Open **WTF** in the Receive menu. It starts to scan by itself. An antenna for 2.4 GHz helps a lot.

| Setting | Meaning |
| --- | --- |
| `BT+Wi-Fi`, `Bluetooth`, `Wi-Fi` | What to listen for. There is only one radio, so the first one takes turns |
| `P1 1/6/11` | Only the three usual Wi-Fi channels |
| `P2 balanced` | Mostly those, and the others in turn |
| `P3 all` | Channels 1 to 13 equally |
| `Sound` | Beeps when something is found, faster the stronger it is |
| `Log` | Writes `LOGS/WTF.CSV` on the SD card: each device when it appears, and when it has been gone for 30 seconds with its first, strongest and last signal |
| `LNA`, `VGA`, `AMP` | Gain. 32, 32 and 0 to begin with |

When something matches, the app stays on its channel for up to 4.5 seconds, then goes on scanning.

`heard` counts every intact Wi-Fi or Bluetooth announcement, of any device. If it stays at 0, nothing is being received: check the antenna and the gain.

## What a hit means

| Shown | Because of |
| --- | --- |
| **LIKELY FLOCK** (red, high beep) | A network or device name with `Flock`, `FS Ext Battery`, `Penguin` or `Pigvision`, or a name of ten digits together with maker code 09C8 |
| **Possibly Flock** (yellow, lower beep) | Only the first half of the address, a ten-digit name, or that maker code. **Other products share these**, so expect false alarms |
| **LAB** (blue, low beep) | A network named exactly `WTF-LAB-01`: your own test beacon, never counted as a camera |

**CLOSER** and **FARTHER** appear when the signal keeps rising or falling for several seconds. Walls, cars and how you hold the antenna change it as
well. The dB values are roughly dBm but not calibrated, and say nothing about the distance in metres.

## What it cannot see

- Cameras that only use the mobile network, or whose Wi-Fi and Bluetooth are off.
- Wi-Fi at 5 GHz, and networks that announce themselves faster than 1 Mbit/s, as some newer ones do.
- Bluetooth names that a device only gives when asked. This app never asks.
- Whatever is sent while it listens to another channel.

## Testing it

Set up an ESP32 or any access point of your own that announces `WTF-LAB-01` in 2.4 GHz, on channel 6 for example. It should appear in blue within a few
seconds. Please only walk up to things where you are allowed to be.

## Credits

The signatures are from What-The-Flock by [WhatIsInCreedmoor](https://github.com/WhatIsInCreedmoor/What-The-Flock) and
[spuder](https://github.com/spuder/What-The-Flock), [Flock You](https://github.com/colonelpanichacks/flock-you), and the address research of
[NitekryDPaul](https://github.com/NitekryDPaul). The code is new and shares none with them. GPL-2.0-or-later. Not affiliated with Flock Safety.
