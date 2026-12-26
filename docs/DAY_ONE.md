# Day one

## Before it arrives

- [ ] `tools/build.sh` succeeds, `make -C host-ui test` and `pytest` pass
- [ ] Buy: 50 ohm SMA dummy load, 30 dB SMA attenuator, short SMA cable, a USB cable that carries data
- [ ] Format the 32 GB card as **FAT32**, one partition
- [ ] `tools/make_sdcard.sh /path/to/card` (about 400 MB; most is map data)
- [ ] Optional: unzip `world_map.zip` from Mayhem's `world_map` release into `ADSB/`

**The larger card later:** 64 GB and up ships as exFAT, which this firmware is built to support. If one is not recognised, reformat it as FAT32. Buy it for sustained write speed, not size:

| Capture | Data rate | 1 hour | Hours on ~29 GB |
|---|---|---|---|
| 96 kS/s C16 | 0.4 MB/s | 1.4 GB | 21 |
| 500 kS/s C16 | 2 MB/s | 7.2 GB | 4 |
| 500 kS/s C8 | 1 MB/s | 3.6 GB | 8 |
| 2 MS/s C8 | 4 MB/s | 14.4 GB | 2 |

FAT32 also limits one file to 4 GB. That is the practical reason to move to exFAT for long recordings.

## 1. Look before you power it

- [ ] Attach the antenna or dummy load before power, and never transmit with the port open
- [ ] Never feed it more than **-5 dBm**. See [Handhelds near the HackRF](#handhelds-near-the-hackrf) before keying one up
- [ ] Note the seller, board markings and any existing version. H2 units are clones with different screens, CPLDs and audio chips
- [ ] Battery models: charge first

## 2. First boot, on the firmware it came with

- [ ] Hold the middle button to power on. Some H2+ units need one click on, two clicks off
- [ ] White screen: power off, hold **UP** while powering on, wait 10 s. Then try **DOWN**
- [ ] Black screen: the same with **LEFT**
- [ ] Take a photo of the version, in case you want to go back
- [ ] It receives something: Receive > Audio, WFM, a local FM station

## 3. Back up, then flash

Choose **HackRF** in the main menu, connect USB, then:

```sh
hackrf_info
hackrf_spiflash -r factory-backup.bin
hackrf_spiflash -w out/portapack-mayhem-firmware.bin
```

- [ ] Backup saved somewhere safe before writing
- [ ] Reset the device; the version shown matches `out/VERSION`
- [ ] `tools/reflash_check.py record`, commit `flashed.sha256`

Later updates need no PC: Utilities > Flash Utility > the `.ppfw.tar` that `make_sdcard.sh` put in `FIRMWARE/`. It updates firmware and apps together.

**If it won't start**, enter DFU mode: hold DFU, press and release RESET, release DFU. On battery models hold DFU while pressing the knob, then connect USB.

```sh
dfu-util --device 1fc9:000c --alt 0 --download out/hackrf_usb.dfu
hackrf_spiflash -w out/portapack-mayhem-firmware.bin
```

If it hangs only with the SD card inserted, take the card out and boot without it. More: [Won't boot](https://github.com/portapack-mayhem/mayhem-firmware/wiki/Won't-boot).

## 4. Receive tests

- [ ] SD card detected; Receive menu shows **Bench Meter**. A grey icon with an SD error means that app and the firmware are from different builds
- [ ] Audio app on a NOAA weather channel (162.400 to 162.550 MHz)
- [ ] Bench Meter on the same channel: the level moves when you change LNA and VGA, and drops with the antenna off
- [ ] Start log, wait 10 s, Stop log: `LOGS/BENCHMTR.CSV` has about 10 rows. Set the clock first
- [ ] Open and close Bench Meter 10 times. A freeze or "guru meditation" is a cleanup bug the PC build cannot find
- [ ] Capture 10 s to C16, copy it to the PC, run `labiq info` and `rx_nfm.py` on it
- [ ] `rx_nfm.py --sdr --freq 162.55e6 --out noaa.wav` with your local NOAA frequency (first real test of the SoapySDR path)

## 5. Transmit tests, into the dummy load only

Needs an amateur licence that covers the frequency. The files are only written for amateur bands.

- [ ] Antenna **off**, dummy load **on**, RF amp **off**, TX gain **0**
- [ ] Copy `fm.C16` and `fm.TXT` to `CAPTURES/`; play with Replay, looping off
- [ ] The SDS100 a metre away hears a 1 kHz tone at very low level
- [ ] Check the frequency error on the SDS100, and the spectrum on a second receiver if you have one
- [ ] Repeat with DMR, then P25. These carry no voice, so the scanner may stay silent. Capture them on a second receiver and decode with DSD-FME: colour code 1, NAC 293
- [ ] From the PC, HackRF mode, same dummy load:

```sh
hackrf_transfer -t dmr.c8 -f 440500000 -s 2000000 -b 1750000 -a 0 -x 0
```

- [ ] To see level against gain: HackRF > 30 dB attenuator > second receiver, starting at gain 0

A dummy load still leaks. If the scanner hears it across the room, lower the gain. Do not move to an antenna until you have checked harmonics: HackRF has no output filtering for them.

## Handhelds near the HackRF

The dummy load goes on whichever radio is **transmitting**. For receive tests that is the handheld.

HackRF One's rated maximum input is -5 dBm (0.3 mW). A 5 W handheld is +37 dBm. Worst case, both on tuned antennas in free space:

| Handheld | At the HackRF, 1 m away | Distance to reach -5 dBm |
|---|---|---|
| 5 W, 440 MHz | about +16 dBm | about 11 m |
| 1 W, 440 MHz | about +9 dBm | about 5 m |
| 5 W, 146 MHz | about +26 dBm | about 34 m |
| 1 W, 146 MHz | about +19 dBm | about 15 m |

So for tests in one room:

- [ ] Handheld on low power, into a dummy load rated for at least its full power (small SMA loads are often only 1 to 2 W)
- [ ] HackRF with a dummy load or nothing on its antenna port. Leakage is plenty of signal
- [ ] AMP off, LNA and VGA low, then raise the gain until the signal is clear. Low gain helps against overload; do not count on it against damage
- [ ] Never cable a handheld to the HackRF without enough attenuation, rated for the power: 5 W needs about 70 dB to be comfortable
