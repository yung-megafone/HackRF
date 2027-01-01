> **P25 apps for PortaPack Mayhem**<br>
> **TEST VERSION 2 // RECEIVE ONLY**

# P25 Trunk 2

Follows the clear calls of a P25 trunked system, those of **Phase 1 and Phase 2** (TDMA). Receive only.

> [!IMPORTANT]
> **Not yet confirmed on the air.** It passes its tests on the PC, and [DSD-FME](https://github.com/lwvmobile/dsd-fme) understands
> the signals they use. If your system has no Phase 2 calls, use [P25 Trunk](../p25_trunk/README.md), which is.

Which of the trunking apps to use: see [Getting started](../../docs/p25/GETTING_STARTED.md#4-which-app). If P25 Trunk shows `Not 4660: Phase 2` on your system, you need this one.

<table>
<tr>
<td align="center"><img src="img/waiting.png" width="240" alt="P25 Trunk 2 on a control channel, waiting for a call"><br>On the control channel</td>
<td align="center"><img src="img/call.png" width="240" alt="P25 Trunk 2 playing a call"><br>A Phase 2 call, with its slot</td>
</tr>
</table>

It works and looks like [P25 Trunk](../p25_trunk/README.md): enter a control channel or search for one, then calls play by themselves.
**Hold** and **Skip** are the same too. What differs:

| On the screen | Meaning |
| --- | --- |
| `slot 1`, `slot 2` | A Phase 2 call. Two calls share its frequency, and this is the one you hear |
| `Not 4660: no plan yet` | The system has not yet sent its channel plan, or its network number (WACN), without which Phase 2 cannot be unscrambled. Both pass by themselves |
| `Not 4660: 4 slots` | A kind of channel that is not supported |

A Phase 2 call that is already going on is heard after up to half a second: only then is it certain that it is not encrypted.

Not followed: encrypted calls, also not with a key (there is no room for that; [P25 Trunk](../p25_trunk/README.md) can, in Phase 1, and [P25 P2 Keyed](../p25_p2_keyed/README.md) in Phase 2), private (radio to radio) calls, calls announced only in multi-block messages, and systems whose control
channel itself is Phase 2.

The speech codec of Phase 2 is AMBE+2, a technology of Digital Voice Systems, Inc.; the decoder is our own, with tables from mbelib.
What the [legal notes](../../docs/p25/LEGAL.md) say about IMBE goes for it too.
