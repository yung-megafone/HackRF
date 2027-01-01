"""WTF: whole Wi-Fi and Bluetooth LE frames as I/Q through the receivers, and the matching and tracking."""
import struct
import subprocess
import zlib
from pathlib import Path

import numpy as np
import pytest

CLI = Path(__file__).parent / "build/wtf_cli"
FLOCK_MAC, BATTERY_MAC, OTHER_MAC = "70:C9:4E:01:02:03", "58:8E:81:0A:0B:0C", "00:11:22:33:44:55"
NOTHING, LAB, POSSIBLE, LIKELY = range(4)


def run(*args, data=b""):
    r = subprocess.run([CLI, *map(str, args)], input=data, capture_output=True, check=True)
    return r.stdout.decode().splitlines()


def mac(text):
    return bytes.fromhex(text.replace(":", ""))


# ---- 802.11b, 1 Mbit/s, one sample per chip after a fractional delay ----

BARKER = np.array([1, -1, 1, 1, -1, 1, 1, 1, -1, -1, -1])


def wifi_frame(sender=OTHER_MAC, ssid=b"Cafe", channel=6, kind=8, extra=b""):
    """Without its checksum."""
    to = b"\xff" * 6
    head = bytes([kind << 4, 0, 0, 0]) + to + mac(sender) + (to if kind == 4 else mac(sender)) + b"\x10\x00"
    fixed = b"" if kind == 4 else bytes(8) + struct.pack("<HH", 100, 0x431)
    tags = bytes([0, len(ssid)]) + ssid + bytes([1, 4, 0x82, 0x84, 0x8B, 0x96]) + (b"" if kind == 4 else bytes([3, 1, channel]))
    return head + fixed + tags + extra


def bits(data):
    return np.unpackbits(np.frombuffer(data, np.uint8), bitorder="little")


def wifi_bits(frame, signal=0x0A, good=True):
    frame = frame + struct.pack("<I", zlib.crc32(frame) ^ (not good))
    head = bits(struct.pack("<BBH", signal, 4, 8 * len(frame)))
    crc = 0xFFFF
    for b in head:
        crc = (crc << 1 ^ (0x1021 if (crc >> 15) ^ b else 0)) & 0xFFFF
    crc ^= 0xFFFF
    plain = np.concatenate([np.ones(128, int), bits(struct.pack("<H", 0xF3A0)), head, [crc >> k & 1 for k in range(15, -1, -1)], bits(frame)])
    state, out = 0x1B, []
    for b in plain:
        s = int(b) ^ (state >> 3 & 1) ^ (state >> 6 & 1)
        state = (state << 1 | s) & 0x7F
        out.append(s)
    return np.array(out)


def wifi_iq(frame, delay=0.0, ppm=0.0, **how):
    """ppm: of the sender's clock; its carrier is off by as much."""
    phase = np.cumsum(wifi_bits(frame, **how)) % 2
    chips = (np.repeat(1 - 2 * phase, 11) * np.tile(BARKER, len(phase))).astype(float)
    up = 8
    # Chips shaped as by a transmitter and a receiver filter of together some 14 MHz.
    t = np.arange(-4 * up, 4 * up + 1) / up
    pulse = np.sinc(t * 1.15) * np.hanning(len(t))
    fine = np.convolve(np.kron(chips, np.eye(1, up)[0]), pulse)
    at = (np.arange(len(chips) + 8) * (1 + ppm * 1e-6) + delay) * up
    x = np.interp(at, np.arange(len(fine)), fine, right=0)
    return x * np.exp(2j * np.pi * ppm * 1e-6 * 2437e6 / 11e6 * np.arange(len(x)))


# ---- Bluetooth LE ----

def advert(sender=OTHER_MAC, *tags, kind=0, random=False):
    body = mac(sender)[::-1] + b"".join(bytes([len(d) + 1, t]) + d for t, d in tags)
    return bytes([kind | random << 6, len(body)]) + body


def ble_bits(packet, channel, good=True):
    crc = 0x555555
    for b in bits(packet):  # as the standard draws it, most significant bit first
        out = (crc >> 23) ^ int(b)
        crc = (crc << 1 & 0xFFFFFF) ^ (0x65B if out else 0)
    crc ^= not good
    data = [*bits(packet), *[crc >> k & 1 for k in range(23, -1, -1)]]
    reg = [1] + [channel >> k & 1 for k in range(5, -1, -1)]  # positions 0 to 6
    white = []
    for b in data:
        out = reg[6]
        white.append(int(b) ^ out)
        reg = [out] + reg[:6]
        reg[4] ^= out
    return np.concatenate([bits(b"\xaa" + struct.pack("<I", 0x8E89BED6)), white])


def ble_iq(packet, channel, delay=0.0, offset=0.0, **how):
    """At 4 MHz, 1 MHz above the middle, where the app tunes to."""
    up = 32
    nrz = np.repeat(np.append(2.0 * ble_bits(packet, channel, **how) - 1, [0, 0]), up)  # and switching off takes a moment
    t = np.arange(-up, up + 1) / up
    g = np.exp(-2 * (np.pi * 0.5 * t) ** 2 / np.log(2))
    phase = np.cumsum(np.convolve(nrz, g / g.sum(), "same")) * np.pi / 2 / up
    at = np.arange(len(nrz) // 8 - 1) * 8 + delay * 8
    x = np.exp(1j * np.interp(at, np.arange(len(phase)), phase))
    return x * np.exp(2j * np.pi * (1e6 + offset) / 4e6 * np.arange(len(x)))


# ---- what the radio makes of it ----

def air(frames, gap=3000, level=0.3, snr=None, dc=0.0, seed=1):
    """snr: over the whole sampled bandwidth"""
    rng = np.random.default_rng(seed)
    parts = [np.zeros(gap)]
    for f in frames:
        parts += [f * np.exp(2j * np.pi * rng.random()), np.zeros(gap + int(rng.integers(0, 999)))]
    x = np.concatenate(parts + [np.zeros(8192)]) * level
    if snr is not None:
        x = x + (rng.normal(size=len(x)) + 1j * rng.normal(size=len(x))) * level * 10 ** (-snr / 20) / 2 ** 0.5
    x = (x + dc) * 127
    return np.stack([x.real, x.imag], 1).round().clip(-128, 127).astype(np.int8).tobytes()


def frames(lines, kind):
    return [bytes.fromhex(l.split()[2]) for l in lines if l.startswith(kind)]


def hits(lines):
    out = []
    for l in lines:
        if l.startswith("hit"):
            _, level, reason, address, channel, *name = l.split(" ", 5)
            out.append((int(level), address, int(channel), name[0] if name else ""))
    return out


WIFI = [wifi_frame(FLOCK_MAC, b""), wifi_frame(OTHER_MAC, b"Flock-A1B2C3"), wifi_frame(FLOCK_MAC, b"", kind=4),
        wifi_frame(OTHER_MAC, b"WTF-LAB-01"), wifi_frame()]
WIFI_HITS = [(POSSIBLE, FLOCK_MAC, 6, ""), (LIKELY, OTHER_MAC, 6, "Flock-A1B2C3"), (POSSIBLE, FLOCK_MAC, 6, ""), (LAB, OTHER_MAC, 6, "WTF-LAB-01")]


@pytest.mark.parametrize("delay", [0, 0.25, 0.5, 0.75])
@pytest.mark.parametrize("ppm", [-45, 0, 45])
def test_wifi(delay, ppm):
    got = run("wifi", 6, data=air([wifi_iq(f, delay, ppm) for f in WIFI], dc=0.03 - 0.02j))
    assert frames(got, "wifi") == WIFI
    assert hits(got) == WIFI_HITS


def test_wifi_noise():
    # 2 dB over 11 MHz is 12 dB in a symbol.
    got = run("wifi", 6, data=air([wifi_iq(wifi_frame(), 0.1, 20)] * 60, snr=2))
    assert len(frames(got, "wifi")) >= 54


def test_wifi_back_to_back_and_long():
    long = wifi_frame(FLOCK_MAC, b"x", extra=bytes([221, 250]) + bytes(250) + bytes([221, 250]) + bytes(250))
    got = run("wifi", 1, data=air([wifi_iq(long), wifi_iq(WIFI[1])] * 20, gap=300))
    assert frames(got, "wifi") == [long[:256], WIFI[1]] * 20


def test_wifi_rejects():
    data = air([wifi_iq(WIFI[1], good=False), wifi_iq(WIFI[1], signal=0x14), wifi_iq(WIFI[1])])
    assert frames(run("wifi", 6, data=data), "wifi") == [WIFI[1]]


PENGUIN = advert(BATTERY_MAC, (1, b"\x06"), (9, b"Penguin-1234567890"))
BLE = [PENGUIN, advert(BATTERY_MAC), advert(OTHER_MAC, (9, b"1234567890"), (0xFF, b"\xc8\x09\x01")), advert(OTHER_MAC, (1, b"\x06"), (0xFF, b"\x4c\x00" + bytes(22)))]


@pytest.mark.parametrize("channel", [37, 38, 39])
@pytest.mark.parametrize("delay", [0, 0.3, 0.5, 0.8])
@pytest.mark.parametrize("offset", [-100e3, 0, 100e3])
def test_bluetooth(channel, delay, offset):
    got = run("bluetooth", channel, data=air([ble_iq(f, channel, delay, offset) for f in BLE], dc=0.05 + 0.04j))
    assert frames(got, "bluetooth") == BLE
    assert hits(got) == [(LIKELY, BATTERY_MAC, channel, "Penguin-1234567890"), (POSSIBLE, BATTERY_MAC, channel, ""), (LIKELY, OTHER_MAC, channel, "1234567890")]


@pytest.mark.parametrize("offset", [0, 80e3])
def test_bluetooth_noise(offset):
    # 9 dB over 4 MHz is 15 dB in the channel.
    got = run("bluetooth", 38, data=air([ble_iq(PENGUIN, 38, 0.4, offset)] * 60, snr=9))
    assert len(frames(got, "bluetooth")) >= 54


def test_bluetooth_rejects():
    data = air([ble_iq(PENGUIN, 37, good=False), ble_iq(PENGUIN, 38), ble_iq(PENGUIN, 37)])
    assert frames(run("bluetooth", 37, data=data), "bluetooth") == [PENGUIN]


@pytest.mark.parametrize("kind,one,lowest", [("wifi", lambda: wifi_iq(wifi_frame()), -40), ("bluetooth", lambda: ble_iq(PENGUIN, 37), -30)])
def test_level(kind, one, lowest):
    for db in range(0, lowest, -6):
        got = [int(l.split()[1]) for l in run(kind, 37, data=air([one()] * 3, level=10 ** (db / 20))) if l.startswith(kind)]
        assert len(got) == 3 and all(abs(g - db) <= 2 for g in got), (db, got)


@pytest.mark.parametrize("kind", ["wifi", "bluetooth"])
def test_silent_on_noise(kind):
    rng = np.random.default_rng(3)
    assert run(kind, 37, data=rng.normal(0, 30, 2 << 23).clip(-128, 127).astype(np.int8).tobytes()) == []


# ---- matching ----

def match(kind, frame, channel=6):
    line = run("match", data=f"{kind} {channel} {frame.hex()}\n".encode())[0]
    return None if line == "-" else hits([line])[0][0]


@pytest.mark.parametrize("name,level", [(b"Flock-1", LIKELY), (b"my FLOCK", LIKELY), (b"FS Ext Battery", LIKELY), (b"Penguin-3", LIKELY), (b"Pigvision", LIKELY),
                                        (b"WTF-LAB-01", LAB), (b"WTF-LAB-010", None), (b"Floc", None), (b"", None), (b"1234567890", None)])
def test_network_names(name, level):
    assert match("wifi", wifi_frame(ssid=name)) == level


def test_lab_beacon_is_never_a_camera():
    assert match("wifi", wifi_frame(FLOCK_MAC, b"WTF-LAB-01")) == LAB
    assert match("wifi", wifi_frame(FLOCK_MAC, b"WTF-LAB-01", kind=4)) is None


def test_bluetooth_names():
    for name, level in [(b"fs ext battery", LIKELY), (b"Flock", LIKELY), (b"1234567890", POSSIBLE), (b"123456789", None), (b"12345678901", None)]:
        assert match("bluetooth", advert(OTHER_MAC, (9, name)), 37) == level
    assert match("bluetooth", advert(OTHER_MAC, (0xFF, b"\xc8\x09")), 37) == POSSIBLE
    assert match("bluetooth", advert(OTHER_MAC, (0xFF, b"\x09\xc8")), 37) is None
    # Random addresses may start with anything.
    assert match("bluetooth", advert(BATTERY_MAC, random=True), 37) is None
    assert match("bluetooth", advert(BATTERY_MAC, kind=3), 37) is None


def test_damaged_lengths():
    rng = np.random.default_rng(4)
    lines = []
    for k in range(4000):
        n = int(rng.integers(8, 60))
        f = bytearray(rng.integers(0, 256, n, np.uint8).tobytes())
        f[0] = (0x80, 0x40, 0x00)[k % 3]
        lines.append(f"{'wifi' if k % 2 else 'bluetooth'} 6 {f.hex()}")
    assert len(run("match", data="\n".join(lines).encode())) == 4000


# ---- channels, lock, trend ----

def slots(radios, profile, ms):
    got = [int(x) for x in run("scan", radios, profile, ms)]
    change = [0] + [k for k in range(1, ms) if got[k] != got[k - 1]]
    return [got[k] for k in change], np.diff(change)


def test_scan_profiles():
    channels, dwell = slots(2, 1, 5000)
    assert channels[:7] == [1, 6, 11, 1, 6, 11, 1] and set(dwell) == {125}
    channels, _ = slots(2, 2, 9000)
    assert channels[:15] == [1, 6, 11, 1, 6, 11, 2, 1, 6, 11, 1, 6, 11, 3, 1]
    assert set(channels) == set(range(1, 14))
    channels, dwell = slots(2, 3, 5000)
    assert channels[:14] == [*range(1, 14), 1] and set(dwell) == {110}
    channels, _ = slots(1, 2, 1000)
    assert channels[:4] == [37, 38, 39, 37]
    channels, _ = slots(0, 2, 15000)
    assert channels[:13] == [37, 38, 39, 1, 6, 11, 1, 6, 11, 2, 37, 38, 39]
    assert set(channels) == set(range(1, 14)) | {37, 38, 39}


def track(lines, radios=0, profile=2):
    return run("track", radios, profile, data="\n".join(lines).encode())


def test_lock():
    got = track([f"100 6 {OTHER_MAC} -60 {LIKELY} Flock", "1899", "1901"])
    assert got[1].split()[1:3] == ["6", "1"] and got[2].split()[1:3] == ["6", "1"] and got[3].split()[2] == "0"
    # Not for ever, even if it goes on sending; and then others get their turn.
    got = [l.split() for l in track([f"{t} 6 {OTHER_MAC} -60 {LIKELY}" for t in range(100, 6000, 100)]) if l[0].isdigit()]
    held = [int(l[0]) for l in got if l[2] == "1"]
    gap = [b for a, b in zip(held, held[1:]) if b - a > 100]
    assert held[0] == 100 and gap == [5100]
    # A prefix has to come twice within 1.2 s on the same channel.
    assert track([f"100 6 {FLOCK_MAC} -60 {POSSIBLE}"])[1].split()[2] == "0"
    assert track([f"100 6 {FLOCK_MAC} -60 {POSSIBLE}", f"1000 6 {FLOCK_MAC} -60 {POSSIBLE}"])[-3].split()[2] == "1"
    assert track([f"100 6 {FLOCK_MAC} -60 {POSSIBLE}", f"1000 1 {FLOCK_MAC} -60 {POSSIBLE}"])[-3].split()[2] == "0"


def test_encounter():
    got = track([f"100 6 {OTHER_MAC} -80 {LIKELY}", f"5000 6 {OTHER_MAC} -50 {LIKELY}", f"9000 6 {OTHER_MAC} -70 {LIKELY}", "45000", f"46000 6 {OTHER_MAC} -75 {LIKELY}"])
    assert [l for l in got if l[:3] in ("fir", "end")] == [f"first {OTHER_MAC} -80", f"end {OTHER_MAC} -80 -50 -70 3 8900", f"first {OTHER_MAC} -75", f"end {OTHER_MAC} -75 -75 -75 1 0"]


def trend(levels):
    rng = np.random.default_rng(5)
    return [int(l.split()[5]) for l in track([f"{200 * k} 6 {OTHER_MAC} {int(v + rng.normal(0, 2))} {LIKELY}" for k, v in enumerate(levels)]) if l[0].isdigit()]


def test_trend():
    assert max(trend(np.linspace(-85, -50, 60))) >= 2 and min(trend(np.linspace(-85, -50, 60))) >= 0
    assert min(trend(np.linspace(-50, -85, 60))) <= -2
    assert set(trend(np.full(100, -65))) == {0}


def test_shows_the_likeliest():
    a, b, c = OTHER_MAC, FLOCK_MAC, BATTERY_MAC
    current = lambda lines: [l.split()[3] for l in track(lines) if l[0].isdigit()]
    assert current([f"100 6 {b} -60 2", f"200 6 {a} -80 3", f"300 6 {b} -40 2", f"400 6 {c} -76 3", f"500 6 {c} -70 3", f"4000 6 {b} -90 2"]) == [b, a, a, a, c, b]


def test_many_devices():
    got = track([f"{100 * k} 6 00:00:00:00:00:{k:02X} -60 3 n{k}" for k in range(1, 31)])
    assert [l.split()[2] for l in got if l.startswith("recent")] == [f"n{k}" for k in range(30, 10, -1)]
    assert len([l for l in got if l.startswith("end")]) == 30


# ---- sound ----

def played(hz, ms, tick_us):
    """What the speaker gets, with update() called every tick_us."""
    return np.array(run("beep", hz, ms, tick_us), float)


@pytest.mark.parametrize("hz", [750, 1500, 2250])
@pytest.mark.parametrize("tick_us", [186, 512])
def test_beep(hz, tick_us):
    x = played(hz, 60, tick_us)  # two beeps, at 100 and 400 ms
    on = np.flatnonzero(np.abs(x) > 50) / 24
    assert len(on) and 99 <= on[0] <= 104 and not ((on > 170) & (on < 399)).any() and 455 <= on[-1] <= 470
    middle = x[24 * 115:24 * 155]
    spectrum = np.abs(np.fft.rfft(middle * np.hanning(len(middle)))) ** 2
    at = round(hz * len(middle) / 24000)
    assert spectrum[at - 3:at + 4].sum() > 0.999 * spectrum.sum() and abs(middle.max() - 24000) < 50
    # Nothing that clicks: no step much larger than the tone itself has.
    assert np.abs(np.diff(x)).max() < 24000 * 2 * np.pi * hz / 24000 + 4100


# ---- the app's screen, built by: make -C host-ui APP=wtf ----

SCREEN = Path(__file__).parent.parent / "host-ui/build/wtf"


def sent(address, channel, db, level, reason, name=b""):
    return "msg 154 " + (mac(address) + bytes([channel, db & 255, level, reason]) + name.ljust(33, b"\0")).hex()


def wait(ms):
    return ["msg 3 00"] * (ms * 60 // 1000)


def on_screen(folder, lines):
    r = subprocess.run([SCREEN, folder], input="\n".join([*lines, ""]), text=True, capture_output=True, check=True)
    return [l for l in r.stderr.splitlines() if l.startswith("[beep]")]


@pytest.mark.skipif(not SCREEN.exists(), reason="screen not built: see README")
def test_app_logs_and_beeps(tmp_path):
    penguin = [x for k in range(20) for x in (sent(BATTERY_MAC, 38, -30 + k, LIKELY, 3, b'Pen"guin'), *wait(250))]
    beeps = on_screen(tmp_path, ["touch 90 64", *wait(1000), *penguin, *wait(40000), sent(OTHER_MAC, 6, -20, LAB, 1, b"WTF-LAB-01"), *wait(100), "key back"])
    assert {b.split()[1] for b in beeps} == {"2250", "750"}  # the lab beacon is heard at once
    log = (tmp_path / "LOGS/WTF.CSV").read_text().splitlines()
    assert log[0].startswith("time,event,verdict")
    rows = [l.split(",", 1)[1] for l in log[1:]]
    # 64 dB of gain are taken off.
    assert rows[0] == "first,likely,Device name,Bluetooth,38,58:8E:81:0A:0B:0C,\"Pen'guin\",-94,-94,-94,0,1"
    assert rows[1] == "end,likely,Device name,Bluetooth,38,58:8E:81:0A:0B:0C,\"Pen'guin\",-94,-75,-75,4,20"
    assert rows[2] == 'first,LAB,Test beacon,Wi-Fi,6,00:11:22:33:44:55,"WTF-LAB-01",-84,-84,-84,0,1'
    assert rows[3].startswith("end,LAB,")


@pytest.mark.skipif(not SCREEN.exists(), reason="screen not built: see README")
def test_app_beeps_faster_when_closer(tmp_path):
    # -96, -79, -62 and -50 dB without the gain; What-The-Flock has 3000, 1730, 672 and 263 ms for these.
    count = [len(on_screen(tmp_path, [x for _ in range(100) for x in (sent(OTHER_MAC, 6, db, LIKELY, 2, b"Flock"), *wait(100))])) for db in (-32, -15, 2, 14)]
    assert [abs(c - 10000 / ms) < 2 for c, ms in zip(count, (3000, 1730, 672, 263))] == [True] * 4, count


@pytest.mark.skipif(not SCREEN.exists(), reason="screen not built: see README")
def test_app_is_quiet_without_sound_and_log(tmp_path):
    assert not on_screen(tmp_path, ["touch 10 64", *wait(100), sent(FLOCK_MAC, 1, -30, POSSIBLE, 7), *wait(2000), "key back"])
    assert not (tmp_path / "LOGS").exists()
