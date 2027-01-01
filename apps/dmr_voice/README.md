# DMR Voice

Plays DMR calls on one 12.5 kHz channel: clear ones, and encrypted ones with your own keys. Receive only.

> [!IMPORTANT]
> **Not yet confirmed on the air.** It passes its tests on the PC, and [DSD-FME](https://github.com/lwvmobile/dsd-fme) understands
> the signals they use.

It shows the calls in both slots: colour code, talkgroup or called radio, calling radio, encryption, emergency. `Slot` selects which
one is heard. `Auto` takes the one that talks first and stays with it until its call ends. A call is heard once its addresses came in:
at once with the header, after about 0.3 s when you tune into a running call.

Calls marked as encrypted stay silent unless you have their key. Some radios scramble without marking it; such calls cannot be told
apart and play as garble. It stays on its channel: it does not follow trunked systems.

## Your own keys

The app decrypts calls of radios whose keys you have. It cannot find a key. Only for your own radios, or those whose operator gave you
the key. It reads `DVKEYS.TXT` in the top folder of the SD card when it starts, one key a line, at most 16:

```
# what   type  key ID       key (hexadecimal, spaces allowed)
DMR      RC4   5            A1B2C3D4E5
DMR      AES   5            00112233445566778899AABBCCDDEEFF0123456789ABCDEFFEDCBA9876543210
DMR      BP    87
```

- **RC4** is Enhanced Privacy: 10 digits. **AES** has 64, or 32 for AES-128. Key IDs are decimal, 1 to 255.
- **BP** is Motorola's Basic Privacy with a key number of 1 to 255. It has no key ID on the air, so the first BP line is used for all.
- [P25 Voice](../p25_voice/README.md) reads the same file; each app skips the other's lines.

The app shows how many keys it has read, or the first line that is wrong. A wrong key with the right ID plays as noise. Not supported:
DES, and schemes that only one maker uses.

> [!WARNING]
> Anyone with the card can read the keys.

## About

The framing was written from the ETSI standard TS 102 361. The speech codec is AMBE+2, a technology of Digital Voice Systems, Inc.;
the decoder is our own, with tables from mbelib. What the [legal notes](../../docs/p25/LEGAL.md) say about IMBE, and about what you may
listen to, goes for it too.

It is not in the releases: build it with `tools/build.sh`, as described in the [main README](../../README.md#build).
