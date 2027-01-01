#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0
"""Running machines, watched live while you change the module under them from another terminal.

    judge/live.py [MACHINES]

Makes its own machines (ten, unless told otherwise) and takes them away at
Ctrl-C. In each, a witness never stops reading, checking and writing its
memory, and says every 50 ms how far it is. A line is a machine: the pages it
has read back and checked, how fast it went for the last seconds, the longest
it was held up, the pages that were not as they must be. The colour is that
of the module loaded at that moment. Run it as the user whose `vx` works.
"""
import collections
import os
import shutil
import signal
import subprocess
import sys
import threading
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import judge

MODULE = "/sys/module/virtax_host"
COLOURS, BARS = (45, 214, 177, 114, 210, 228, 75), " ▁▂▃▄▅▆▇█"


class Watched(threading.Thread):
    """What a machine's witness says, as it says it."""

    def __init__(self, machine, width):
        super().__init__(daemon=True)
        self.machine, self.first, self.last = machine, None, None
        self.speeds, self.most = collections.deque(maxlen=width), 1
        self.start()

    def run(self):
        said = subprocess.Popen(["vx", "machine", "exec", self.machine, "--no-terminal", "--", "/witness", "/run/told"],
                                stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
        before = None
        for line in said.stdout:
            now = tuple(map(int, line.split()))
            self.first = self.first or now
            # Two looks make one bar, so that a bar is a tenth of a second.
            if before is None or now[0] - before[0] >= 95e6:
                if before:
                    speed = (now[1] - before[1]) / (now[0] - before[0])
                    self.most = max(self.most * 0.995 if self.most != 1 else 0, speed)
                    self.speeds.append((speed, Watched.colour))
                before = now
            self.last = now
        self.last = None


Watched.colour = COLOURS[0]


def module(seen, last):
    """The version and the build loaded now. Its directory is missing for a moment while the name changes hands."""
    try:
        with open(f"{MODULE}/version") as version, open(f"{MODULE}/notes/.note.gnu.build-id", "rb") as note:
            last = version.read().strip(), note.read()[16:].hex()[:12]
    except OSError:
        pass
    Watched.colour = seen.setdefault(last, COLOURS[len(seen) % len(COLOURS)])
    return last


def draw(watched, now, began):
    paint = f"\033[1;38;5;{Watched.colour}m"
    seconds = int(time.monotonic() - began)
    lines = [f"{paint}virtax_host {now[0]}\033[0m  build {now[1]}     {len(watched)} machines, "
             f"{seconds // 60}:{seconds % 60:02} without a stop", "",
             "\033[2mmachine   pages checked   speed, a bar is 0.1 s" + " " * (watched[0].speeds.maxlen - 21) +
             "longest pause   bad\033[0m"]
    for at, one in enumerate(watched):
        bars, colour = "", None
        for speed, painted in list(one.speeds):
            bars += (f"\033[38;5;{painted}m" if painted != colour else "") + BARS[max(0 if not speed else 1, min(8, round(speed / one.most * 7)))]
            colour = painted
        bars += "\033[0m" + " " * (one.speeds.maxlen - len(one.speeds))
        if one.last:
            lines.append(f"{at:>7}   {2 * (one.last[1] - one.first[1]):>13,}   {bars}   {one.last[3] / 1e6:>10.1f} ms   "
                         + (f"{one.last[2]:>3}" if not one.last[2] else f"\033[1;31m{one.last[2]:>3}\033[0m"))
        else:
            lines.append(f"{at:>7}   does not answer")
    sys.stdout.write("\033[H" + "".join(f"{line}\033[K\n" for line in lines[:shutil.get_terminal_size().lines - 1]) + "\033[J")
    sys.stdout.flush()


def main(count=10):
    if subprocess.run(["gcc", "-O2", "-static", "-o", f"{judge.HERE}/witness", f"{judge.HERE}/witness.c"]).returncode:
        raise SystemExit("the witness does not compile: it takes gcc and libc's static library")
    machines, width = judge.Machines(lambda text: print(f"# {text}", flush=True)), max(20, shutil.get_terminal_size().columns - 52)
    signal.signal(signal.SIGTERM, signal.default_int_handler)
    try:
        machines.start(count, "256M")
        print("# waiting until each has gone once round its memory", flush=True)
        machines.settle()
        watched, seen, now, began = [Watched(machine, width) for machine in machines.ids], {}, ("?", "?"), time.monotonic()
        sys.stdout.write("\033[?25l\033[2J")
        while True:
            now = module(seen, now)
            draw(watched, now, began)
            time.sleep(0.1)
    except KeyboardInterrupt:
        pass
    finally:
        sys.stdout.write("\033[?25h\n")
        print("# taking the machines away", flush=True)
        machines.clear()


if __name__ == "__main__":
    if len(sys.argv) > 2 or "-h" in sys.argv[1:2] or "--help" in sys.argv[1:2]:
        raise SystemExit(__doc__)
    main(*map(int, sys.argv[1:]))
