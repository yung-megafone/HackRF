# M17 Voice

Plays clear [M17](https://m17project.org) calls on one 12.5 kHz channel, Codec 2 at 3200 and 1600 bit/s. Receive only.

> [!IMPORTANT]
> **Not yet tried on the device or on the air.** It passes its tests on the PC, and [DSD-FME](https://github.com/lwvmobile/dsd-fme)
> understands the signals they use.

It shows the access number (CAN), the called and calling station, and the text or repeater callsigns sent along. For a relayed
call `From` is who speaks and `Via` the repeater. When you tune into a running call, sound starts after about a quarter of a second.

Encrypted calls stay silent, and the app shows how they are encrypted. Packets and test signals are only recognized as such.

It is not in the releases: build it with `tools/build.sh`, as described in the [main README](../../README.md#build).
