#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0
"""What a relief must carry whole, looked at from outside, page by page.

Makes regions of its own in the module that is loaded, brings each into the
state where a mistake would show, changes the module under them, and looks
again. Runs beside running machines; needs no hook in virtax_host.

usage: carried.py MODULE.ko [RELAY.ko [wrong=N]]

    point     a frozen layer two machines share still reads as it was written
    below     a page a machine maps from the layer below is unmapped before
              it is written by another way: it never reads an old page again
    zero      a page written as zeros takes memory of its own once written,
              and no other page of zeros changes with it
    written   the pages written since they were last told, and no others
    held      memory counted page for page, and none left at the end

Exits 1 when any of them is not so.
"""
import ctypes
import fcntl
import importlib.machinery
import importlib.util
import mmap
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
loader = importlib.machinery.SourceFileLoader("releve", os.path.join(HERE, "..", "releve"))
releve = importlib.util.module_from_spec(importlib.util.spec_from_loader("releve", loader))
loader.exec_module(releve)

PAGE, PAGES, MOST = os.sysconf("SC_PAGE_SIZE"), 1024, 64
Name, u32, u64 = ctypes.c_char * 64, ctypes.c_uint32, ctypes.c_uint64


def struct(name, *fields):
    return type(name, (ctypes.Structure,), {"_fields_": list(fields)})


# virtax_host's calls, as worker/kernel/src/abi.rs has them (ABI 2).
Layer = struct("Layer", ("name", Name), ("is_", u32), ("reserved", u32))
Region = struct("Region", ("name", Name), ("size", u64), ("depth", u32), ("reserved", u32), ("chain", Layer * MOST))
Create = struct("Create", ("size", u64), ("depth", u32), ("failure", u32), ("over", Name * MOST), ("own", Name),
                ("missing", Name), ("region", Region))
Map = struct("Map", ("region", Name), ("into", Name), ("at", u64), ("failure", u32), ("reserved", u32))
Freeze = struct("Freeze", ("failure", u32), ("reserved", u32), ("own", Name), ("region", Region))
Written = struct("Written", ("region", Name), ("runs", u64), ("capacity", u64), ("count", u64), ("first", u64),
                 ("next", u64), ("failure", u32), ("reserved", u32))
Remove = struct("Remove", ("region", Name), ("failure", u32), ("reserved", u32))
Forget = struct("Forget", ("layer", Name), ("failure", u32), ("reserved", u32))
Write = struct("Write", ("region", Name), ("first", u64), ("size", u64), ("buffer", u64), ("written", u64),
               ("failure", u32), ("reserved", u32))
Take = struct("Take", ("memory", Name), ("size", u64), ("failure", u32), ("mode", u32))
Run = struct("Run", ("first", u64), ("size", u64))


def call(fd, number, argument):
    fcntl.ioctl(fd, 3 << 30 | ctypes.sizeof(argument) << 16 | ord("x") << 8 | number, argument, True)
    if argument.failure:
        raise SystemExit(f"{type(argument).__name__}: failure {argument.failure}")
    return argument


class Made:
    """One region of PAGES pages in a memory of its own, mapped twice as a machine's may be."""

    def __init__(self, control, name, over=(), zeros=False):
        self.control, self.memory, self.layers = control, f"carried-{os.getpid()}-{name}".encode(), []
        wanted = Create(size=PAGES * PAGE, depth=len(over), own=self.fresh())
        for at, layer in enumerate(over):
            wanted.over[at].value = layer
        self.name = call(control, 2, wanted).region.name
        call(control, 4, Map(region=self.name, into=self.memory))
        self.fd = os.open("/dev/virtax-memory", os.O_RDWR | os.O_CLOEXEC)
        call(self.fd, 1, Take(memory=self.memory, mode=1 if zeros else 0))
        if zeros:
            call(control, 15, Write(region=self.name, size=PAGES * PAGE))
            fcntl.ioctl(self.fd, ord("x") << 8 | 3)
        self.one, self.other = (mmap.mmap(self.fd, PAGES * PAGE, mmap.MAP_SHARED) for _ in range(2))

    def fresh(self):
        self.layers.append(self.memory + b"-%d" % len(self.layers))
        return self.layers[-1]

    def freeze(self):
        call(self.control, 5, Freeze(own=self.fresh(), region=Region(name=self.name)))

    def written(self):
        runs = (Run * PAGES)()
        told = call(self.control, 6, Written(region=self.name, runs=ctypes.addressof(runs), capacity=PAGES))
        return {page for run in runs[:told.count]
                for page in range(run.first // PAGE, (run.first + run.size) // PAGE)}

    def remove(self):
        self.one.close()
        self.other.close()
        os.close(self.fd)
        call(self.control, 9, Remove(region=self.name))


def pattern(page, salt=0):
    return ((page * 2654435761 + salt) & (2**64 - 1)).to_bytes(8, "little") * (PAGE // 8)


def put(mapping, page, data):
    mapping[page * PAGE:(page + 1) * PAGE] = data


def get(mapping, page):
    return mapping[page * PAGE:(page + 1) * PAGE]


def main():
    target, relay = sys.argv[1], sys.argv[2:]
    control = os.open("/dev/virtax-control", os.O_RDWR | os.O_CLOEXEC)
    module = releve.Module()
    held = lambda: (lambda has: (has["in_memory"] + has["put_away"]) // PAGE)(module.held())
    bad = []

    def check(what, right, said=""):
        print(f"{'ok   ' if right else 'WRONG'} {what}{'' if right else ': ' + said}", flush=True)
        if not right:
            bad.append(what)

    empty = held()
    point = Made(control, "point")
    for page in range(PAGES):
        put(point.one, page, pattern(page))
    point.freeze()
    base = point.layers[0]
    clone, sister = Made(control, "clone", [base]), Made(control, "sister", [base])
    zeros, told = Made(control, "zeros", zeros=True), Made(control, "told")
    # The clone maps every page of the point read-only, by one of its two mappings.
    before = all(get(clone.one, page) == pattern(page) for page in range(PAGES))
    before &= all(get(zeros.one, page) == bytes(PAGE) for page in range(PAGES))
    for page in range(PAGES):
        put(told.one, page, pattern(page, 7))
    before &= told.written() == set(range(PAGES))
    some = set(range(3, PAGES, 17))
    for page in some:
        put(told.one, page, pattern(page, 8))
    full = held()
    before &= full - empty == 2 * PAGES
    if not before:
        raise SystemExit("carried: the pages are not right before anything is changed")

    was = releve.identity()["version"]
    done = releve.swap(target, say=lambda text: None, **({"relay": relay} if relay else {}))
    print(f"      {was} -> {done['after']['version']}, {done['handover']['regions']} regions, "
          f"{done['handover']['reshaped']} written anew")

    check("held: as much memory as before", held() == full, f"{held()} pages, not {full}")
    check("written: told exactly", (now := told.written()) == some, f"{len(now)} pages, not {len(some)}")
    for page in range(0, PAGES, 2):
        put(clone.other, page, pattern(page, 1))
    stale = [page for page in range(PAGES) if get(clone.one, page) != pattern(page, 1 if page % 2 == 0 else 0)]
    check("below: a write by one way is read by the other", not stale, f"{len(stale)} old pages")
    lost = [page for page in range(PAGES) if get(sister.one, page) != pattern(page) or
            get(point.one, page) != pattern(page)]
    check("point: the shared layer reads as written", not lost, f"{len(lost)} pages differ")
    for page in range(0, PAGES, 64):
        put(zeros.one, page, pattern(page, 2))
    changed = [page for page in range(PAGES) if get(zeros.other, page) != (pattern(page, 2) if page % 64 == 0 else bytes(PAGE))]
    check("zero: a page of zeros written changes alone", not changed, f"{len(changed)} pages changed")
    more = held() - full
    check("held: a page more for each page written", more == PAGES // 2 + PAGES // 64, f"{more} pages more")
    made = [point, clone, sister, zeros, told]
    for one in reversed(made):
        one.remove()
    for one in reversed(made):
        # A region's own layer, its last, goes with it; those frozen under it stay until they are forgotten.
        for layer in reversed(one.layers[:-1]):
            call(control, 10, Forget(layer=layer))
    check("held: nothing left at the end", held() == empty, f"{held()} pages, not {empty}")
    raise SystemExit(1 if bad else 0)


if __name__ == "__main__":
    main()
