#!/usr/bin/env python3
"""Interactive window for a host-ui build.

  python3 viewer.py build/bench_meter

Arrow keys, Enter and Escape are the front panel; the mouse wheel (or , and .)
is the encoder; click to touch. The slider sets the simulated signal power.
"""
import random
import subprocess
import sys
import tkinter as tk
from pathlib import Path

ZOOM = 2
KEYS = {"Up": "up", "Down": "down", "Left": "left", "Right": "right", "Return": "select", "Escape": "back"}


class Viewer:
    def __init__(self, program):
        sd = Path(__file__).resolve().parent / "build/sdcard"
        sd.mkdir(parents=True, exist_ok=True)
        self.app = subprocess.Popen([program, str(sd)], stdin=subprocess.PIPE, stdout=subprocess.PIPE)
        self.root = tk.Tk()
        self.root.title(Path(program).name)
        self.root.resizable(False, False)
        self.screen = tk.Label(self.root, bd=0)
        self.screen.pack()
        self.power = tk.Scale(self.root, from_=-100, to=0, orient="horizontal", label="Signal power, dBFS")
        self.power.set(-70)
        self.power.pack(fill="x")
        for name, key in KEYS.items():
            self.root.bind(f"<{name}>", lambda _e, k=key: self.send(f"key {k}"))
        for event, clicks in (("<period>", 1), ("<comma>", -1), ("<Button-4>", 1), ("<Button-5>", -1)):
            self.root.bind(event, lambda _e, n=clicks: self.send(f"enc {n}"))
        self.root.bind("<MouseWheel>", lambda e: self.send(f"enc {1 if e.delta > 0 else -1}"))
        self.screen.bind("<Button-1>", lambda e: self.send(f"touch {e.x // ZOOM} {e.y // ZOOM}"))
        self.report()
        self.root.after(1000, self.second)

    def send(self, command):
        try:
            self.app.stdin.write(f"{command}\nshot -\n".encode())
            self.app.stdin.flush()
            header = self.app.stdout.readline()
            if not header:
                raise BrokenPipeError
        except BrokenPipeError:
            self.root.destroy()  # the app's own message is on stderr
            return
        width, height = map(int, header.split()[1:3])
        frame = tk.PhotoImage(data=header + self.app.stdout.read(width * height * 3))
        self.frame = frame.zoom(ZOOM)  # keep a reference, Tk does not
        self.screen.configure(image=self.frame)

    def report(self):
        self.root.after(100, self.report)
        self.send(f"power {round(self.power.get() + random.gauss(0, 1))}")

    def second(self):
        self.root.after(1000, self.second)
        self.send("tick")


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    Viewer(sys.argv[1]).root.mainloop()
