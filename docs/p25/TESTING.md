> **P25 apps for PortaPack Mayhem**<br>
> **TEST VERSION 2 // RECEIVE ONLY**

# Testing and reporting

So far, only P25 Trunk has been used on the air with one trunked system and one PortaPack H2. Other radios, systems and places are
what this test is for. **"It works here" is a useful report too.**

## Contents

1. [What to try](#1-what-to-try)
2. [What to send](#2-what-to-send)
3. [What not to send](#3-what-not-to-send)
4. [Known limits](#4-known-limits)

---

## 1. What to try

The first ones matter most.

| | Try | Look for |
| --- | --- | --- |
| 1 | Start all the apps on your PortaPack | Do they start, and can you leave and come back? |
| 2 | P25 Voice on a channel in use | Clear sound? Right talkgroup and radio? |
| 3 | P25 Trunk on your system's control channel | Does it follow call after call? Are calls missed while it says `waiting`? |
| 4 | P25 Trunk 2 on a system with Phase 2 calls | Does it play them, clean and without gaps? Does the slot change from call to call? |
| 5 | **Hold**, **Free** and **Skip** in P25 Trunk | Does it stay with, or leave, the talkgroup? |
| 6 | **Search** in P25 Trunk | Does it find a control channel, and how long does it take? |
| 7 | Weak signals, and simulcast systems | Compare with another receiver |
| 8 | Your own radios with your own keys, in P25 Voice, P25 Trunk and P25 P2 Keyed | AES-256, AES-128, ADP |
| 9 | Leave an app running for an hour | Does the picture stay clean? |

## 2. What to send

Copy this and fill in what you know:

```text
App and version:        P25 Voice, test 2   (the app shows it when it starts)
PortaPack:              H1 / H2 / H4
Signal:                 Phase 1 / Phase 2; conventional / trunked; single site / simulcast
On the screen:          Offset      Err      NAC
Gain:                   AMP      LNA      VGA
What I did:
What happened:
What I expected:
Another receiver:       does SDRTrunk, DSD-FME or a scanner play the same signal?
```

- A **photo of the screen** helps with nearly everything.
- For bad sound: a short recording, of traffic that you may record and pass on.
- If the display freezes or fills with noise: after how long, and what the app was doing.

## 3. What not to send

> [!CAUTION]
> **Never send your `DVKEYS.TXT`, or a photo of it.** The type of key (for example "AES-256") is all a report needs.

Leave out recordings of calls that are private or sensitive, and anything you are not allowed to pass on.

## 4. Known limits

These are not bugs, so there is no need to report them:

- DES and transmitting are not supported, nor are control channels that are Phase 2 themselves.
- The trunking apps follow **one call at a time** and miss others meanwhile.
- Each leaves out the calls it has no room for: P25 Trunk those of Phase 2, P25 P2 Keyed those of Phase 1, P25 Trunk 2 encrypted ones.
- They do not follow private (radio to radio) calls.
- When you tune into a running call, sound can take up to half a second to start.
- The clock in the list of calls is the PortaPack's own. Set it in Mayhem's settings.
