#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""The pictures in the apps' READMEs, from the PC preview (host-ui), with made-up calls.

  release/screenshots.py     needs the previews (make -C host-ui APP=p25_voice, and the other P25 apps) and the tests' Python packages
"""
import os
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

from PIL import Image

REPO = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(REPO / "tests"))
from test_trunk import BASE, CONTROL, OTHER, SITE, VOICE, grant, plan  # noqa: E402

GROUP, RADIO, NAC = 4660, 7654321, 0x293
CONTROL_CHANNEL, TALK, ENDED = 2, 4, 5


def state(activity, group=0, radio=0, playing=False, blocks=(), algorithm=0, key=0, errors=0, offset=140):
    """dv::P25State as the message to the app."""
    b = struct.pack("<IIHHhBB6?BB", group, radio, NAC, key, offset, activity, algorithm, bool(group), True, False,
                    bool(algorithm), bool(algorithm), playing, errors, len(blocks))
    return "msg 113 " + (b + b"".join(blocks).ljust(30, b"\0")).ljust(68, b"\0").hex()


def wait(ms):
    return ["msg 3 00"] * (ms * 60 // 1000)


def shot(app, name, *commands, files=(), frequency):
    with tempfile.TemporaryDirectory() as card:
        for file, text in files:
            (Path(card) / file).write_text(text)
        out = subprocess.run([REPO / "host-ui/build" / app, card], input="\n".join([*commands, "shot -", ""]).encode(),
                             capture_output=True, check=True, env={**os.environ, "HOST_HZ": str(frequency)}).stdout
    target = REPO / "apps" / app / "img" / f"{name}.png"
    target.parent.mkdir(exist_ok=True)
    Image.frombytes("RGB", (240, 320), out[-240 * 320 * 3:]).save(target, optimize=True)


def main():
    keys = [("DVKEYS.TXT", "P25 RC4 0x123 0123456789\nP25 AES 0x123 " + "00112233445566778899AABBCCDDEEFF" * 2 + "\n")]
    call = state(TALK, GROUP, RADIO, True, errors=1)
    shot("p25_voice", "waiting", files=keys, frequency=VOICE)
    earlier = [call, state(ENDED, GROUP, RADIO), state(TALK, 200, 1234567, True), state(ENDED, 200, 1234567)]
    shot("p25_voice", "playing", *earlier, call, frequency=VOICE)
    shot("p25_voice", "key", state(TALK, GROUP, RADIO, True, algorithm=0x84, key=0x123), files=keys, frequency=VOICE)
    shot("p25_voice", "muted", state(TALK, GROUP, RADIO, algorithm=0x84, key=0x123), frequency=VOICE)

    control = state(CONTROL_CHANNEL, blocks=[plan(), SITE])

    def call_to(hz, group, radio):
        return [state(CONTROL_CHANNEL, blocks=[plan(), SITE, grant(hz, group, radio)]), *wait(100), state(TALK, group, radio, True, errors=1)]

    first, other = call_to(VOICE, GROUP, RADIO), call_to(OTHER, 200, 1234567)
    before = [*wait(100), *other, *wait(1700)]
    shot("p25_trunk", "waiting", *wait(100), control, *wait(300), frequency=CONTROL)
    shot("p25_trunk", "call", *before, *first, *wait(300), frequency=CONTROL)
    for name, button in (("hold", 0), ("search", 2)):
        shot("p25_trunk", name, *(before + first if name == "hold" else wait(100)), f"touch {40 + 80 * button} 142", *wait(300), frequency=CONTROL)

    # Phase 2: a channel plan for TDMA, and the numbers of the network.
    network = bytes([0x3B, 0, 0, 0xBE, 0xE0, 0x03, 0xA2, 0x01, 0x07, 0x70])
    tdma = plan(iden=1, opcode=0x33, low=3, base=VOICE - 200 * 12500, spacing=12500)
    about = state(CONTROL_CHANNEL, blocks=[tdma, SITE, network])
    message = grant(BASE, GROUP, RADIO)
    message = message[:3] + (1 << 12 | 200 * 2 + 1).to_bytes(2, "big") + message[5:]
    for app, how in (("p25_trunk2", {}), ("p25_p2_keyed", {"algorithm": 0x84, "key": 0x123})):
        shot(app, "waiting", *wait(100), about, *wait(300), files=keys, frequency=CONTROL)
        shot(app, "call", *wait(100), about, state(CONTROL_CHANNEL, blocks=[message]), *wait(100), state(TALK, GROUP, RADIO, True, errors=1, **how),
             *wait(300), files=keys, frequency=CONTROL)


if __name__ == "__main__":
    main()
