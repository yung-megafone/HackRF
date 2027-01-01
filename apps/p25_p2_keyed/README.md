> **P25 apps for PortaPack Mayhem**<br>
> **TEST VERSION 2 // RECEIVE ONLY**

# P25 P2 Keyed

Follows the **Phase 2 (TDMA) calls** of a P25 trunked system: clear ones, and encrypted ones that you have the key of. Receive only.

> [!IMPORTANT]
> **Not yet confirmed on the air.** It passes its tests on the PC, and [DSD-FME](https://github.com/lwvmobile/dsd-fme) with the same
> keys decrypts the signals they use.

There are three trunking apps, as one with everything does not fit in the memory that an app gets:

| | Phase 1 calls | Phase 2 calls |
| --- | --- | --- |
| [P25 Trunk](../p25_trunk/README.md) | Clear, and with your keys | No |
| [P25 Trunk 2](../p25_trunk2/README.md) | Clear | Clear |
| **P25 P2 Keyed** | No | Clear, and with your keys |

<table>
<tr>
<td align="center"><img src="img/waiting.png" width="240" alt="P25 P2 Keyed on a control channel, waiting for a call"><br>On the control channel</td>
<td align="center"><img src="img/call.png" width="240" alt="P25 P2 Keyed playing a call"><br>An encrypted call, played with your key</td>
</tr>
</table>

It works and looks like [P25 Trunk](../p25_trunk/README.md): enter a control channel or search for one, then calls play by themselves.
**Hold** and **Skip** are the same too. The control channel itself has to be Phase 1, as it usually is.

## Your own keys

They come from the same file as those of the other P25 apps, **`DVKEYS.TXT`**: see [how to write it](../p25_voice/README.md#your-own-keys), and for
whose radios it is meant. When the app starts, it says how many P25 keys it read. ADP (RC4), AES-128 and AES-256 work.

With at least one key, the app also goes to calls announced as encrypted, as only the call itself tells which key it has. If that is not one
of yours, it goes back and leaves the talkgroup alone for a minute. A key that has the right number but is not the right one gives
noise: no receiver can tell.

## The screen

| On the screen | Meaning |
| --- | --- |
| `slot 1`, `slot 2` | Two calls share a frequency, and this is the one you hear |
| `ADP`, `AES-128`, `AES-256` | The call is encrypted and you have its key |
| `Not 4660: encrypted` | This call was left out because it is encrypted and you do not have its key |
| `Not 4660: Phase 1` | This call was left out: use one of the other two apps for it |
| `Not 4660: no plan yet` | The system has not yet sent its channel plan, or its network number (WACN), without which Phase 2 cannot be unscrambled. Both pass by themselves |
| `Not 4660: 4 slots` | A kind of channel that is not supported |

A call is heard from its start. One that is already going on is heard after up to half a second, when its next encryption sync is complete.

Not followed: private (radio to radio) calls, calls announced only in multi-block messages, and systems whose control channel itself is Phase 2.

The speech codec of Phase 2 is AMBE+2, a technology of Digital Voice Systems, Inc.; the decoder is our own, with tables from mbelib.
What the [legal notes](../../docs/p25/LEGAL.md) say about IMBE and about keys goes for this app too.
