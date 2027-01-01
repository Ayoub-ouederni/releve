#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0
"""The put-away limit through reliefs, with a program that writes as fast as it can.

usage: limit.py DIRECTORY MODULE.ko MODULE.ko [slow]    (slow: `kept` and `filling`, for slow_disk.sh)

For a host without machines: it gives the module put-away orders of its own,
with files in DIRECTORY (on a disk), and leaves it with none.

    kept      reliefs while memory pours into the put-away file: what is held
              goes over the limit by no more than a relief may lift it; and on a
              slowed disk, where a relief may have to try again, the writer
              never waits much longer than the disk makes it wait anyway
    full      the file full and the writer waiting for room: the relief is
              refused, and nothing is held over the limit
    idle      the file full, the memory too, and nobody writing: refused as well,
              as what is written meanwhile could not be put away after
    filling   the relief comes as the file fills up: once it is full, nothing is
              held over the limit
    after     with room again the writer goes on, a relief works, and every
              page reads as it was written last
    asked     a put-away turned on and off all along, as a worker may: each
              order stays as it was given, whatever relief was under way
    strict    0.1.28 refuses a limit 0.1.27 takes, with memory put away under
              it: 0.1.27 has it all again
"""
import contextlib
import mmap
import os
import random
import signal
import sys
import threading
import time

import carried
from carried import PAGE, Made, get, pattern, put, releve

MIB = 2**20 // PAGE
KEEP = 64 * MIB
# carry/state.c, CARRY_MOST_PAGES.
LIFT = 64 * MIB


class Writer:
    """Writes a region from end to end, over and over when it has `rounds`, in a process of its own.

    With `ready`, the patterns written out beforehand, it goes ten times as fast."""

    def __init__(self, control, pages, rounds, ready=None):
        carried.PAGES = self.pages = pages
        self.region, self.shared = Made(control, f"limit-{rounds}"), mmap.mmap(-1, PAGE)
        self.child = os.fork()
        if not self.child:
            mine = mmap.mmap(self.region.fd, pages * PAGE, mmap.MAP_SHARED)
            for at in range(pages * rounds):
                if self.shared[8]:
                    break
                if ready:
                    mine[at * PAGE:(at + 1) * PAGE] = ready[at * PAGE:(at + 1) * PAGE]
                else:
                    put(mine, at % pages, pattern(at % pages, at // pages))
                self.shared[:8] = (at + 1).to_bytes(8, "little")
            os._exit(0)

    def written(self):
        return int.from_bytes(self.shared[:8], "little")

    def end(self, now=False):
        self.shared[8] = now
        os.waitpid(self.child, 0)
        self.child = 0

    def wrong(self):
        """Pages that do not read as they were written last."""
        last = self.written()
        return [page for page in range(self.pages) if get(self.region.other, page) !=
                (pattern(page, (last - 1 - page) // self.pages) if page < last else bytes(PAGE))]


class Watch(threading.Thread):
    """The most memory the module says it holds, asked all the time, and the longest the writer went without a page."""

    def __init__(self, writer=None):
        super().__init__(daemon=True)
        self.module, self.writer, self.most, self.longest, self.over = releve.Module(), writer, 0, 0, False
        self.start()

    def run(self):
        seen, since = None, time.monotonic()
        while not self.over:
            self.most = max(self.most, self.module.held()["in_memory"] // PAGE)
            if self.writer and (now := self.writer.written()) != seen:
                self.longest = max(self.longest, time.monotonic() - since)
                seen, since = now, time.monotonic()
            time.sleep(0.0005)

    def since(self):
        was, self.most, self.longest = (self.most, self.longest * 1000), 0, 0
        return was

    def end(self):
        self.over = True
        self.join()
        self.module.close()
        return self.since()


def main():
    where, modules = sys.argv[1], {releve.module_file(path)["version"]: path for path in sys.argv[2:4]}
    module, bad = releve.Module(), []
    control = os.open("/dev/virtax-control", os.O_RDWR | os.O_CLOEXEC)
    file_now = ""
    paths = [os.path.join(where, f"releve-limit-{name}") for name in ("large", "small")]

    def check(what, right, said=""):
        print(f"{'ok   ' if right else 'WRONG'} {what}{'' if right else f': {said}'}", flush=True)
        if not right:
            bad.append(what)

    def order(path, keep, pages=0):
        nonlocal file_now
        if pages:
            with open(path, "wb") as file:
                os.posix_fallocate(file.fileno(), 0, pages * PAGE)
        for _ in range(50):
            # Busy while pages of what was just removed are still on their way out of the last file.
            with contextlib.suppress(OSError):
                failure = module.order_put_away(path, keep)
                break
            time.sleep(0.2)
        else:
            raise SystemExit("limit: the module stays busy with the last file")
        file_now = path
        if failure:
            raise SystemExit(f"limit: the module does not take the order to put away in {path}: failure {failure}")

    class Late(releve.Carry):
        """Hands over once the put-away file has no more than so much room."""
        room = None

        def do(self, command):
            while self.room and command.startswith("hand-over") and module.held()["room"] // PAGE > self.room:
                time.sleep(0.0005)
            return super().do(command)

    releve.Carry = Late

    def relief(when_room_is=None):
        now, Late.room = releve.identity()["version"], when_room_is
        try:
            releve.swap(next(path for version, path in modules.items() if version != now), say=lambda text: None)
        except releve.Refused as refused:
            return str(refused)

    def kept():
        nonlocal writer
        order(paths[0], KEEP, 768 * MIB)
        writer = Writer(control, 512 * MIB, 1000)
        watch = Watch(writer)
        time.sleep(2)
        alone, rests = watch.since()
        refused = [why for why in (relief() for _ in range(8)) if why]
        most, longest = watch.end()
        writer.end(now=True)
        print(f"      {writer.written() // MIB} MiB written, 8 reliefs, {len(refused)} refused {refused[:1] or ''}")
        print(f"      held at most {alone // MIB} MiB without a relief and {most // MIB} with them; the limit is {KEEP // MIB}")
        print(f"      the writer waited {rests:.0f} ms at most without a relief and {longest:.0f} with them")
        check("kept: reliefs are done while it writes", not refused and writer.written() > KEEP)
        check("kept: over the limit by a relief's share at the most", most <= max(alone, KEEP) + LIFT + MIB, f"{most // MIB} MiB")
        if slow:
            check("kept: the writer waits for the disk, and not for a relief", longest <= 2 * rests + 250, f"{longest:.0f} ms")
        check("kept: every page as it was written last", not (wrong := writer.wrong()), f"{len(wrong)} pages")
        writer.region.remove()
        writer = None

    def filling():
        nonlocal writer
        held, told, ready = [], [], mmap.mmap(-1, 256 * MIB * PAGE)
        for page in range(256 * MIB):
            ready[page * PAGE:(page + 1) * PAGE] = pattern(page, 0)
        for room in (60, 30, 12, 5):
            order(paths[1], releve.NO_LIMIT, 96 * MIB)
            order(paths[1], KEEP)
            writer = Writer(control, 256 * MIB, 1, ready)
            late = threading.Thread(target=lambda: told.append(relief(when_room_is=room * MIB)))
            late.start()
            seen = -1
            while not seen or seen != writer.written():
                seen = writer.written()
                time.sleep(1.5)
            held.append(module.held()["in_memory"] // PAGE)
            order(paths[1], releve.NO_LIMIT)
            writer.end()
            late.join()
            wrong = writer.wrong()
            check(f"filling: every page as it was written last, {room} MiB before the file is full", not wrong, f"{len(wrong)} pages")
            writer.region.remove()
            writer = None
            order("", releve.NO_LIMIT)
        print(f"      {len(told)} reliefs as the file fills up, {len([why for why in told if why])} refused; "
              f"then held {', '.join(f'{one / MIB:.1f}' for one in held)} MiB")
        check("filling: nothing over the limit once it is full", max(held) <= KEEP, f"{max(held) / MIB:.1f} MiB")

    writer, slow = None, sys.argv[4:] == ["slow"]
    try:
        if slow:
            kept()
            order("", releve.NO_LIMIT)
            filling()
            return bad
        kept()

        order("", releve.NO_LIMIT)
        order(paths[1], KEEP, 48 * MIB)
        writer = Writer(control, 110 * MIB, 1)
        writer.end()
        time.sleep(0.5)
        why = relief()
        check("idle: the relief is refused", why and "is full" in why, str(why))
        check("idle: every page as it was written last", not (wrong := writer.wrong()), f"{len(wrong)} pages")
        writer.region.remove()

        writer, watch, seen = Writer(control, 256 * MIB, 1), Watch(), -1
        while not seen or seen != writer.written():
            seen = writer.written()
            time.sleep(0.5)
        check("full: the writer waits for room", 0 < seen < writer.pages, f"{seen} pages written")
        why = relief()
        check("full: the relief is refused", why, "it was done")
        print(f"      {why}")
        watch.end()
        check("full: nothing over the limit", (held := module.held()["in_memory"] // PAGE) <= KEEP, f"{held // MIB} MiB")
        order(paths[1], releve.NO_LIMIT)
        writer.end()
        check("after: a relief works", not (why := relief()), why)
        check("after: every page as it was written last", not (wrong := writer.wrong()), f"{len(wrong)} pages")
        writer.region.remove()
        writer = None

        order("", releve.NO_LIMIT)
        filling()
        over, undone, orders = threading.Event(), [], 0
        reliefs = threading.Thread(target=lambda: ([relief() for _ in range(12)], over.set()))
        reliefs.start()
        while not over.is_set():
            order(paths[1], KEEP)
            on = module.held()["room"]
            time.sleep(random.random() * 0.004)
            order("", releve.NO_LIMIT)
            time.sleep(0.004)
            undone += [orders] if module.held()["room"] or not on else []
            orders += 1
        reliefs.join()
        print(f"      {orders} times on and off during 12 reliefs")
        check("asked: every order stays as it was given", not undone and orders > 20, f"{len(undone)} did not")

        if {"0.1.27", "0.1.28"} <= set(modules):
            if releve.identity()["version"] != "0.1.27":
                releve.swap(modules["0.1.27"], say=lambda text: None)
            order(paths[0], KEEP, 768 * MIB)
            writer = Writer(control, 128 * MIB, 1)
            writer.end()
            order(paths[0], 1)
            time.sleep(1)
            why = relief()
            check("strict: 0.1.28 refuses", why and "0.1.28 does not take this put-away order" in why, str(why))
            check("strict: 0.1.27 has the machines", releve.identity()["version"] == "0.1.27" and not releve.loaded("virtax_carry"))
            order(paths[0], KEEP)
            check("strict: every page as it was written last", not (wrong := writer.wrong()), f"{len(wrong)} pages")
    finally:
        if writer:
            if writer.child:
                os.kill(writer.child, signal.SIGKILL)
            order(file_now, releve.NO_LIMIT)
            writer.region.remove()
        order("", releve.NO_LIMIT)
        for path in filter(os.path.exists, paths):
            os.unlink(path)
    return bad


if __name__ == "__main__":
    raise SystemExit(1 if main() else 0)
