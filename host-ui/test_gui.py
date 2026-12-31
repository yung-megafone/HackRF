#!/usr/bin/env python3
"""Drives the PC build of Bench Meter and checks pixels and the CSV log."""
import subprocess
import sys
import tempfile
from pathlib import Path

PROGRAM = str(Path(sys.argv[1]).resolve())


def hue(rgb):
    """"green", "red" or None, whatever shade the theme uses."""
    r, g, b = rgb
    return "green" if g > max(r, b) + 60 else "red" if r > max(g, b) + 60 else None


def run(*commands):
    """Return (list of screens, CSV lines). A screen is a function (x, y) -> RGB."""
    with tempfile.TemporaryDirectory() as sd:
        script = "\n".join(commands) + "\n"
        out = subprocess.run([PROGRAM, sd], input=script.encode(), stdout=subprocess.PIPE, check=True).stdout
        log = Path(sd, "LOGS/BENCHMTR.CSV")
        rows = log.read_text().split() if log.exists() else []
    head = b"P6 240 320 255\n"
    size = len(head) + 240 * 320 * 3
    assert len(out) % size == 0
    screens = []
    for at in range(0, len(out), size):
        assert out[at:at + len(head)] == head
        body = out[at + len(head):at + size]
        screens.append(lambda x, y, b=body: tuple(b[(y * 240 + x) * 3:][:3]))
    return screens, rows


BAR_Y = 16 + 4 * 16 + 4 + 8  # title bar + row 4 + offset + middle of the bar


def test_bar_shows_level_and_peak():
    (s,), _ = run("power -25", "power -50", "shot -")
    assert hue(s(118, BAR_Y)) == "green" and hue(s(122, BAR_Y)) != "green"  # -50 dBFS is half of 240 px
    assert hue(s(178, BAR_Y)) == "red"                               # the peak stays at -25 dBFS


def test_reset_clears_the_peak():
    (s,), _ = run("power -25", "touch 60 192", "shot -")
    assert hue(s(178, BAR_Y)) != "red" and hue(s(118, BAR_Y)) != "green"


def test_log_has_one_row_per_second_with_data():
    _, rows = run("power -10", "touch 180 192", "power -70", "power -60", "tick", "tick",
                  "power -50", "tick", "touch 180 192", "power -1", "tick")
    assert rows[0] == "time,freq_hz,lna,vga,amp,min_dbfs,avg_dbfs,max_dbfs"
    assert [r.split(",")[1:] for r in rows[1:]] == [
        ["146520000", "32", "32", "0", "-70", "-65", "-60"],
        ["146520000", "32", "32", "0", "-50", "-50", "-50"]]


def test_encoder_changes_the_gain_that_is_logged():
    _, rows = run("key down", "enc 1", "touch 180 192", "power -70", "tick")
    assert rows[1].split(",")[3] == "34"


def test_keypad_opens_and_back_returns():
    (before, keypad, after), _ = run("shot -", "key select", "shot -", "key back", "shot -")
    diff = lambda a, b: any(a(x, y) != b(x, y) for x in range(0, 240, 3) for y in range(16, 320, 3))
    assert diff(before, keypad) and not diff(before, after)


for name, test in list(globals().items()):
    if name.startswith("test_"):
        test()
        print("ok", name)
