# The dial

| Gesture | Result | Decided by |
|---|---|---|
| Press | Select | Firmware |
| Hold 5 s | Closes the app, then deep sleep | Firmware, `patches/0001-hold-select-to-power-off.patch` |
| Double press | Cuts the power on some H2 units | The battery board, **not** the firmware |

## Limits

- **The double press cannot be removed in firmware.** Mayhem has no code for it. On the H2 an IP5306-type power chip watches the dial itself and cuts the supply. Only a hardware change stops that: separating the dial from the chip's KEY pin, which then needs its own power button.
- **Deep sleep is not a disconnected battery.** Radio and screen are off, but the board still draws some current. On units without a battery gauge the RX and TX LEDs stay on. Press RESET to start again.
- The battery board may have a long press of its own. If the power drops before 5 s, that is the board.
- Holding Select no longer repeats it.
- The 5 s hold is off in Mic TX, Morse Practice, Morse Radio TX and all standalone apps (`.ppmp`), where a held Select can be push-to-talk or a Morse key.

## Which switch is the dial?

Works on any firmware, so do it before flashing. Utilities > Debug > Buttons Test:

- [ ] Turn the dial: the two bottom squares change
- [ ] Press the dial once: the **centre** square of the cross lights. That is Select, and the patch applies
- [ ] If your unit has a separate middle button, press it too and note which square lights
- [ ] If the dial lights the top-right square (DFU) or nothing, stop: the patch watches Select and needs changing

Then find out who handles the double press:

- [ ] Main menu > HackRF, confirm. Mayhem is no longer running
- [ ] Double press the dial. If the power goes off, the battery board did it

## Flash

The firmware image changed, so copying apps is not enough. Start HackRF mode, connect USB, then:

```sh
tools/reflash_check.py check        # "firmware CHANGED", or no flashed.sha256 yet
hackrf_info
hackrf_spiflash -r backup-before-dial.bin
hackrf_spiflash -w out/portapack-mayhem-firmware.bin
tools/reflash_check.py record
tools/make_sdcard.sh /path/to/card  # every SD app must match the new image
```

Recovery is in [`DAY_ONE.md`](DAY_ONE.md#3-back-up-then-flash).

## Check on the device

On battery, USB unplugged, antenna off or dummy load on:

- [ ] One press on a menu item opens it, once
- [ ] Hold the dial on a menu item: it opens once and does not repeat
- [ ] Hold for 4 s and release: stays on. Twice in a row: still on
- [ ] Hold for 5 s: the screen goes dark. Time it, about 5 s
- [ ] RESET starts it again, with the settings kept
- [ ] The same from inside Audio, and with the screen already asleep
- [ ] While recording in Capture: after RESET the file opens in Replay
- [ ] Mic TX into the dummy load: hold Select for 10 s. It keeps transmitting and does not power off
- [ ] Leave Mic TX, hold 5 s: powers off again
- [ ] Digit editing by holding Select on a frequency field still works
