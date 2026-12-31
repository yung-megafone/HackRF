# The dial

| Gesture | Result | Decided by |
|---|---|---|
| Press | Select | Firmware |
| Double press | Cuts the power on some H2 units | The battery board, **not** the firmware |

Mayhem has no code for the double press. On the H2 an IP5306-type power chip watches the dial itself and cuts the supply. Only a hardware change stops that: separating the dial from the chip's KEY pin, which then needs its own power button.

To confirm it on your unit: main menu > HackRF, confirm, then double press the dial. Mayhem is not running in that mode, so if the power goes off, the battery board did it.

A 5 s hold to power off was built and dropped, because it could not replace the double press. It is in the git history (commit d494a6e).
