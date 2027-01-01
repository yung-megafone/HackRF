# NXDN Voice

Plays clear NXDN calls on one channel, 6.25 kHz (NXDN48) or 12.5 kHz (NXDN96) wide: choose the width at the upper right. Receive only.

> [!IMPORTANT]
> **Not yet confirmed on the air.** It passes its tests on the PC, and [DSD-FME](https://github.com/lwvmobile/dsd-fme) understands
> the signals they use.

It shows the access number (RAN), the talkgroup or called radio, the calling radio and emergency calls. A call is heard once its
details came in: at once with the header, after about 0.4 s (6.25 kHz) or 0.2 s (12.5 kHz) when you tune into a running call.

Conventional and Type-C systems. Encrypted calls and calls with the full rate codec are shown but stay silent. Control channels are
only recognized as such. Not supported: Type-D (IDAS) trunking and Japan's DCR.

The speech codec is AMBE+2, a technology of Digital Voice Systems, Inc.; the decoder is our own, with tables from mbelib. What the
[legal notes](../../docs/p25/LEGAL.md) say about IMBE goes for it too.

It is not in the releases: build it with `tools/build.sh`, as described in the [main README](../../README.md#build).
