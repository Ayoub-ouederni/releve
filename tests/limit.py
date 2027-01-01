#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0
"""The put-away limit through reliefs, with a program that writes as fast as it can.

usage: limit.py DIRECTORY MODULE.ko MODULE.ko [slow|kept]    (slow: `kept`, `filling`, `lowered`, for slow_disk.sh;
                                                            kept: that alone, and no times, for on_debug_kernel.sh)

For a host without machines: it gives the module put-away orders of its own,
with files in DIRECTORY (on a disk), and leaves it with none.

    kept      reliefs while memory pours into the put-away file: what is held
              goes over the limit by no more than a relief may lift it; and the
              writer is never left waiting while the disk has nothing to write
    full      the file full and the writer waiting for room: the relief is
              refused, and nothing is held over the limit
    idle      the file full, the memory too, and nobody writing: refused as well,
              as what is written meanwhile could not be put away after
    filling   the relief comes as the file fills up: once it is full, nothing is
              held over the limit
    lowered   the worker asks for a limit far under what is held: the relief waits
              until enough is put away, for six seconds, and does not slow that down
    lifted    the worker lifts the limit, as a relief hands over, while the writer
              waits for room: the relief has it go on, and is done at once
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
# carry/state.c, CARRY_SPARE_PAGES and CARRY_MOST_PAGES.
SHARE = 16 * MIB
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
    """Asked all the time: the most memory the module says it holds; the longest the writer went without a page; and
    the longest it did with nothing on its way to the disk under `where`, in milliseconds."""

    def __init__(self, writer=None, where="/"):
        super().__init__(daemon=True)
        disk = os.stat(where).st_dev
        self.module, self.writer, self.seen, self.over = releve.Module(), writer, [0, 0, 0], False
        self.disk = open(f"/sys/dev/block/{os.major(disk)}:{os.minor(disk)}/inflight", encoding="ascii")
        self.start()

    def run(self):
        page, wrote = None, time.monotonic()
        busy = wrote
        while not self.over:
            held, now = self.module.held()["in_memory"] // PAGE, time.monotonic()
            self.disk.seek(0)
            if self.writer and self.writer.written() != page:
                page, wrote, busy = self.writer.written(), now, now
            elif int(self.disk.read().split()[1]):
                busy = now
            self.seen = [max(was, new) for was, new in zip(self.seen, (held, (now - wrote) * 1000, (now - busy) * 1000))]
            time.sleep(0.0005)

    def since(self):
        was, self.seen = self.seen, [0, 0, 0]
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
        """Hands over once the put-away file has no more than so much room, or once something else is done."""
        room = before = None

        def do(self, command):
            while self.room and command.startswith("hand-over") and module.held()["room"] // PAGE > self.room:
                time.sleep(0.0005)
            if Late.before and command.startswith("hand-over"):
                before, Late.before = Late.before, None
                before()
            return super().do(command)

    releve.Carry = Late

    def relief(when_room_is=None, say=lambda text: None):
        now, Late.room = releve.identity()["version"], when_room_is
        try:
            releve.swap(next(path for version, path in modules.items() if version != now), say=say)
        except releve.Refused as refused:
            return str(refused)

    def kept():
        nonlocal writer
        order(paths[0], KEEP, 768 * MIB)
        writer = Writer(control, 512 * MIB, 1000)
        watch = Watch(writer, where)
        refused, spells = [], ([], [])
        time.sleep(2)
        for _ in range(8):
            # In turns with as long without one.
            spells[0].append(watch.since())
            began = time.monotonic()
            refused += [why for why in [relief()] if why]
            lasted = time.monotonic() - began
            spells[1].append(watch.since())
            time.sleep(lasted)
        spells[0].append(watch.end())
        writer.end(now=True)
        (alone, rests, idle), (most, waits, left) = ([max(each) for each in zip(*spell)] for spell in spells)
        print(f"      {writer.written() // MIB} MiB written, 8 reliefs, {len(refused)} refused {refused[:1] or ''}")
        print(f"      held at most {alone // MIB} MiB without a relief and {most // MIB} with them; the limit is {KEEP // MIB}")
        print(f"      the writer waited {rests:.0f} ms at most without a relief and {waits:.0f} with them; "
              f"with nothing on its way to the disk, {idle:.0f} and {left:.0f}")
        check("kept: reliefs are done while it writes", not refused and writer.written() > KEEP)
        check("kept: over the limit by a relief's share at the most",
              most <= max(alone, KEEP) + (SHARE if slow else LIFT) + MIB, f"{most // MIB} MiB")
        if sys.argv[4:] != ["kept"]:     # a kernel that checks everything is too slow to be timed
            check("kept: the writer waits for the disk, and not for a relief", left <= max(2 * idle, 500), f"{left:.0f} ms")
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

    def lowered():
        nonlocal writer
        took = []
        order(paths[0], releve.NO_LIMIT, 768 * MIB)
        for under in (False, True):
            writer = Writer(control, 400 * MIB, 1)
            writer.end()
            order(paths[0], KEEP)
            began = time.monotonic()
            why = relief() if under else None
            while module.held()["in_memory"] // PAGE > KEEP and time.monotonic() < began + 60:
                time.sleep(0.01)
            took.append(time.monotonic() - began)
            check(f"lowered: every page as it was written last, {'with' if under else 'without'} a relief",
                  not (wrong := writer.wrong()), f"{len(wrong)} pages")
            order(paths[0], releve.NO_LIMIT)
            writer.region.remove()
            writer = None
        print(f"      336 MiB put away in {took[0]:.1f} s without a relief and {took[1]:.1f} with one")
        # `releve` tries for six seconds: a disk may need more to have enough of it.
        check("lowered: the relief is done, or the disk is too slow for it", not why or took[0] > 6 and "not put away yet" in why, why)
        check("lowered: and does not slow down what is put away", took[1] < 1.5 * took[0] + 1.5, f"{took[1]:.1f} s")
        order("", releve.NO_LIMIT)

    def lifted():
        nonlocal writer
        said = []

        def lift():
            nonlocal writer
            # Written from here on, so that it is behind the relay that it waits.
            writer, seen = Writer(control, 256 * MIB, 1), -1
            while not seen or seen != writer.written():
                seen = writer.written()
                time.sleep(0.2)
            # It sleeps for a second from when it last looked, and the module leaves it asleep.
            order(paths[1], releve.NO_LIMIT)

        order(paths[1], releve.NO_LIMIT, 48 * MIB)
        order(paths[1], KEEP)
        Late.before = lift
        why = relief(say=said.append)
        writer.end()
        check("lifted: the relief is done, and at once", not why and not any("not yet: hand" in one for one in said), f"{why} {said}")
        check("lifted: every page as it was written last", not (wrong := writer.wrong()), f"{len(wrong)} pages")
        writer.region.remove()
        writer = None

    writer, slow = None, sys.argv[4:] == ["slow"]
    try:
        if slow:
            kept()
            order("", releve.NO_LIMIT)
            filling()
            lowered()
            return bad
        kept()
        if sys.argv[4:] == ["kept"]:
            return bad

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
        lifted()
        order("", releve.NO_LIMIT)
        lowered()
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
