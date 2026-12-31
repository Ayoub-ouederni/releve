#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0
"""A machine's touch of its memory, and a call of the worker's, stopped in the middle of the old module.

virtax_host built with its own tests' hooks can stop a task at a chosen line
until it is told to go on. That is the worst that can happen to a relief: a
task inside the old code for as long as one likes. The old module must then
never go, the relief must be refused with everything as before, and a relief
asked for again once the task has gone on must succeed.

usage: blocked.py HOOKED.ko NEXT.ko RELAY.ko [traced]
    HOOKED.ko   virtax_host with its own tests' hooks: RELEVE_TEST_HOOKS=y ./releve fetch 0.1.27
                makes modules/hooked/0.1.27/virtax_host.ko
    RELAY.ko    this relay built with its own: make -C carry CARRY_TESTS=y
    traced      with the kernel's function_graph tracer on, which takes the return
                addresses the proof looks for off the stacks
"""
import glob
import mmap
import os
import sys
import time

import carried
from carried import PAGE, PAGES, Made, call, get, pattern, put, releve

HOOKED, NEXT, RELAY = sys.argv[1:4]
TRACED = sys.argv[4:] == ["traced"]
QUICK = dict(calls_ms=300, tries=3, relay=(RELAY,))


def hook(name, value):
    path, = glob.glob(f"/sys/module/virtax_host*/parameters/{name}")
    with open(path, "w") as file:
        file.write(str(value))


def reads(name):
    path, = glob.glob(f"/sys/module/virtax_host*/parameters/{name}")
    return int(releve.slurp(path))


class Stopped:
    """A process doing one thing in virtax_host, stopped at `name`'s line."""

    def __init__(self, name, what):
        hook(name, 1)
        self.name, self.child = name, os.fork()
        if not self.child:
            what()
            os._exit(0)
        until = time.monotonic() + 5
        while reads(name) != 2:
            if time.monotonic() > until:
                hook(name, 0)
                raise SystemExit(f"blocked: nothing stopped at {name}")
            time.sleep(0.001)

    def go_on(self):
        hook(self.name, 0)
        return os.waitpid(self.child, 0)[1] == 0


def trace(how, what):
    with open("/sys/kernel/tracing/set_ftrace_filter", "w") as file:
        for one in what.splitlines() or [""]:
            os.write(file.fileno(), one.encode() + b"\n")
    with open("/sys/kernel/tracing/current_tracer", "w") as file:
        file.write(how)


def main():
    if releve.identity()["version"] != "0.1.27" or not glob.glob("/sys/module/virtax_host/parameters/hold_copied"):
        releve.swap(HOOKED, say=lambda text: None, relay=(RELAY,))
    if TRACED:
        # Of virtax_host, and what a hook waits in: all that would lead back to it is then off the stack.
        trace("function_graph", "*:mod:virtax_host\nmsleep\nschedule_timeout*\n")
    control = os.open("/dev/virtax-control", os.O_RDWR | os.O_CLOEXEC)
    point = Made(control, "point")
    for page in range(PAGES):
        put(point.one, page, pattern(page))
    point.freeze()
    clone, frozen = Made(control, "clone", [point.layers[0]]), Made(control, "frozen")
    put(frozen.one, 5, pattern(5))
    pages = iter(range(PAGES))
    touched, bad = [], []

    def touch():
        page = next(pages)
        touched.append(page)
        # A mapping of the child's own: a memory's mapping does not pass to a child.
        return lambda: put(mmap.mmap(clone.fd, PAGES * PAGE, mmap.MAP_SHARED), page, pattern(page, 1))

    def freeze():
        own = frozen.fresh()
        return lambda: call(control, 5, carried.Freeze(own=own, region=carried.Region(name=frozen.name)))

    ways = (("a machine's touch", "hold_copied", touch), ("a call of the worker's", "hold_freeze_protect", freeze))
    before = releve.identity()

    def check(what, right, said):
        print(f"{'ok   ' if right else 'WRONG'} {what}: {said}", flush=True)
        if not right:
            bad.append(what)

    def whole():
        return (releve.identity() == before and not releve.loaded("virtax_carry") and
                not releve.loaded("virtax_host_old") and
                all(get(clone.other, page) == pattern(page, 1 if page in touched else 0) for page in range(PAGES)) and
                get(frozen.other, 5) == pattern(5))

    for who, name, what in ways:
        # Stopped before the relay came: it went straight in, and no gate knows of it.
        stopped = Stopped(name, what())
        since, why = time.monotonic(), "it was not refused"
        try:
            releve.swap(NEXT, say=lambda text: None, **QUICK)
        except releve.Refused as refused:
            why = str(refused)
        took = time.monotonic() - since
        ended = stopped.go_on()
        check(f"{who} stopped before the relay came", "stays in it by no gate" in why and ended and whole(),
              f"refused in {took:.1f} s: {why}")

        # Stopped by way of the relay: the gate counts it, and does not close on it.
        held, said = [], []

        def say(text):
            said.append(text)
            if text.startswith("the relay stands"):
                held.append(Stopped(name, what()))
            elif text.startswith("not yet: leave"):
                held.append(held.pop().go_on())

        why = "it was not refused"
        try:
            releve.swap(NEXT, say=say, **QUICK)
        except releve.Refused as refused:
            why = str(refused)
        check(f"{who} stopped behind the gate", ("has not ended" in why or "does not end" in why) and held == [True] and whole(), why)

        # Never let go of: the relay must stay as long, and leave when it is asked again.
        held.clear()
        try:
            releve.swap(NEXT, say=lambda text: text.startswith("the relay stands") and held.append(Stopped(name, what())),
                        patience=0, **QUICK)
        except releve.Refused:
            pass
        stays = releve.loaded("virtax_carry") and releve.identity() == before
        ended = held.pop().go_on()
        releve.recover(say=lambda text: None)
        check(f"{who} that does not end", stays and ended and whole(),
              "the relay stayed while it lasted, and left once it had ended")

    done = releve.swap(NEXT, say=lambda text: None, relay=(RELAY,))
    after = all(get(clone.other, page) == pattern(page, 1 if page in touched else 0) for page in range(PAGES))
    check("asked for again with nobody stopped", after and not bad, f"{before['version']} -> {done['after']['version']}")
    for one in (frozen, clone, point):
        one.remove()
        for layer in reversed(one.layers[:-1]):
            call(control, 10, carried.Forget(layer=layer))
    raise SystemExit(1 if bad else 0)


if __name__ == "__main__":
    try:
        main()
    finally:
        if TRACED:
            trace("nop", "")
