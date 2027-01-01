> **P25 apps for PortaPack Mayhem**<br>
> **TEST VERSION 1 // RECEIVE ONLY**

# P25 Voice

Plays **P25 Phase 1** voice calls on one frequency and shows who is talking. For a conventional channel, a repeater or
your own radios. With [your own keys](#your-own-keys) it also plays encrypted calls.

To follow the calls of a trunked system, use [P25 Trunk](../p25_trunk/README.md). New here? Start with
[Getting started](../../docs/p25/GETTING_STARTED.md).

<table>
<tr>
<td align="center"><img src="img/waiting.png" width="240" alt="P25 Voice waiting for a signal"><br>Waiting for a signal</td>
<td align="center"><img src="img/playing.png" width="240" alt="P25 Voice playing a clear call"><br>Playing a clear call</td>
</tr>
<tr>
<td align="center"><img src="img/key.png" width="240" alt="P25 Voice playing an encrypted call with a key"><br>Encrypted, played with your key</td>
<td align="center"><img src="img/muted.png" width="240" alt="P25 Voice with an encrypted call that stays silent"><br>Encrypted, no key: silent</td>
</tr>
</table>

## Use it

1. Open **Receive > P25 Voice**.
2. Enter the frequency of the channel.
3. Set [the gain](../../docs/p25/GETTING_STARTED.md#6-set-the-gain) and the volume (upper right).

Changing the frequency clears the call shown. **Clear** also empties the list of finished calls.

## The screen

| On the screen | Meaning |
| --- | --- |
| `Waiting for P25` | No P25 signal heard yet |
| `Offset` | How far the signal is from your frequency. Within 1000 Hz is fine |
| `Err` | Share of voice bits that arrived wrong: clear up to about 3 %, rough above about 6 % |
| `NAC` | Network access code of the system |
| `Talkgroup` / `To radio` | Who is called: a group, or one radio |
| `From` | The radio that is talking |
| `EMERGENCY` | The call is marked as an emergency |
| `AES-256 key 0x0123` | The call is encrypted, with this type and key ID |

At the upper right of the call:

| State | Meaning |
| --- | --- |
| `PLAYING` | You should hear this call |
| `VOICE` | Someone is talking; the sound has not started yet |
| `muted` | Encrypted, and you do not have the key |
| `ended` | The call is over |
| `control`, `data` | A control channel, or data: nothing to hear |
| `idle` | A signal without a call |

**Finished calls** are listed below: the time, then the called talkgroup or radio, `<`, and the calling radio.

## Your own keys

> [!WARNING]
> Only for your own radios, or those whose operator gave you the key. The app **cannot find a key**. See
> [Legal notes](../../docs/p25/LEGAL.md#2-keys).

Make a text file called **`DVKEYS.TXT`** in the top folder of the SD card, with one key a line:

```text
# system  type  key ID   key (hexadecimal, spaces allowed)
P25       RC4   0x123    0123456789
P25       AES   0x123    00112233445566778899AABBCCDDEEFF0123456789ABCDEFFEDCBA9876543210
```

| Type | Also called | Digits of the key |
| --- | --- | --- |
| `RC4` | ADP | 10 |
| `AES` | AES-256 | 64 |
| `AES` | AES-128 | 32 |

- **Key IDs are hexadecimal**, as the app shows them. If your programming software shows decimal numbers, convert
  them: 291 is `0x123`.
- At most 16 keys. Lines that start with `#` are comments.
- The file is read when the app starts. The app then shows `Keys: 2`, or the first line that it could not read.
- A wrong key with the right ID plays as noise.
- DES is not supported.

> [!CAUTION]
> The keys are not protected: **anyone who has the card can read them.** Do not send the file with a report.

## Limits

One frequency, Phase 1 only, and no transmitting. When you tune into a running call, sound can take a third of a second
to start. What has been tested so far is on the [front page](../../docs/p25/README.md#status).
