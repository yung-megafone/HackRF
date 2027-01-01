> **P25 apps for PortaPack Mayhem**<br>
> **TEST VERSION 1 // RECEIVE ONLY**

# P25 Trunk

Follows the **calls of a P25 trunked system**: clear ones, and encrypted ones that you have the key of. It listens to the control channel, goes to the channel of each
call, plays it, and comes back.

For a single channel, use [P25 Voice](../p25_voice/README.md). New here? Start with
[Getting started](../../docs/p25/GETTING_STARTED.md).

<table>
<tr>
<td align="center"><img src="img/waiting.png" width="240" alt="P25 Trunk on a control channel, waiting for a call"><br>On the control channel</td>
<td align="center"><img src="img/call.png" width="240" alt="P25 Trunk playing a call"><br>Playing a call</td>
</tr>
<tr>
<td align="center"><img src="img/hold.png" width="240" alt="P25 Trunk held on one talkgroup"><br>Held on one talkgroup</td>
<td align="center"><img src="img/search.png" width="240" alt="P25 Trunk searching for a control channel"><br>Searching</td>
</tr>
</table>

## Use it

1. Open **Receive > P25 Trunk**.
2. Enter the frequency of a control channel, or [search for one](#find-a-system).
3. Wait for `NAC`, `System` and `waiting`. Calls now play by themselves.

The frequency at the top **stays on the control channel** while a call plays. The call's own frequency is shown with
the call.

## Find a system

Tune to the band and press **Search**. The app steps through it in 12.5 kHz steps, a little over four a second, and
stops at the first control channel it finds. **Stop** ends the search.

| You are tuned to | It searches |
| --- | --- |
| 769 to 775 MHz | That band |
| 851 to 869 MHz | That band: up to about 6 minutes |
| Anything else | The next 10 MHz upwards: about 3 minutes |

A frequency from a database is faster. A system has several control channels and can change between them: if yours
stops working, try another from its list.

## Hold and Skip

| Button | What it does |
| --- | --- |
| **Hold** | Follows only the talkgroup shown. The button then says **Free**, which ends it |
| **Skip** | Leaves the call, and its talkgroup alone for 5 minutes |

## Your own keys

> [!IMPORTANT]
> Newer than test version 1: there P25 Trunk leaves out all encrypted calls. Not yet confirmed on the air.

The keys come from the same file as those of P25 Voice, **`DVKEYS.TXT`**: see [how to write it](../p25_voice/README.md#your-own-keys), and for
whose radios it is meant. When the app starts, it says how many keys it read.

With at least one P25 key, the app also goes to calls announced as encrypted, as only the call itself tells which key it has. If that is
not one of yours, it goes back at once and leaves the talkgroup alone for a minute. Meanwhile it can miss another call. If you do not
want that, use a card without the file.

## The screen

| On the screen | Meaning |
| --- | --- |
| `No control channel here` | Nothing usable on this frequency: see [Troubleshooting](../../docs/p25/GETTING_STARTED.md#8-troubleshooting) |
| `NAC 293  System 3A2  waiting` | Listening to the control channel of this system |
| `NAC 293  System 3A2  call` | On a call |
| `Talkgroup`, `From` | The group called, and the radio talking |
| `PLAYING` / `VOICE` / `ended` | You should hear it / no sound yet / the call is over |
| `ADP`, `AES-128`, `AES-256` | The call is encrypted and you have its key |
| `MHz  Err` | The call's frequency, and the share of voice bits that arrived wrong |
| `Only talkgroup 4660` | Hold is on |
| `Not 4660: encrypted` | This call was left out because it is encrypted and you do not have its key |
| `Not 4660: Phase 2` | This call was left out because it uses Phase 2 (TDMA) |
| `Not 4660: no plan yet` | The system has not yet said which frequency the channel is on. This passes by itself |

Calls that were played are listed below: the time, the talkgroup, `<`, and the calling radio.

## What it follows

- **One call at a time.** There is one receiver, so other calls are missed while one plays. Hold a talkgroup if you
  care about one in particular.
- It goes back to the control channel 1.5 seconds after the last voice, so that an answer on the same channel is heard.
- **Encrypted calls are left out** unless you have [their key](#your-own-keys). If only the call itself shows that it is encrypted, the app leaves
  that talkgroup for a minute.
- Talkgroups patched together on Motorola systems are followed.

Not followed: Phase 2 (TDMA; the experimental [P25 Trunk 2](../p25_trunk2/README.md) does, and [P25 P2 Keyed](../p25_p2_keyed/README.md) also with your keys), private (radio to radio) calls, and calls announced only in multi-block messages.
What has been tested so far is on the [front page](../../docs/p25/README.md#status).
