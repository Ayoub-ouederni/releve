#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0
"""One relief under running machines, shown: every command, and what it said.

    judge/one.py FROM.ko TO.ko [MACHINES]

Makes its own machines and takes them away. The host's module is changed for
FROM.ko first, under whatever machines it has, and the one it had is put back
at the end. Run it as the user whose `vx` works.
"""
import os
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import judge
import told

os.chdir(os.path.dirname(judge.HERE))


def show(*words):
    print("$ " + " ".join(words), flush=True)
    done = subprocess.run(words, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    print(done.stdout.rstrip() + "\n", flush=True)
    return done.returncode


def processes():
    """The processes that run a machine: those with a thread for its processor."""
    found = subprocess.run("grep -lx virtax-cpu-0 /proc/[0-9]*/task/*/comm 2>/dev/null", shell=True, capture_output=True, text=True)
    return sorted({int(line.split("/")[2]) for line in found.stdout.split()})


def main(before, after, count=4):
    if subprocess.run(["gcc", "-O2", "-static", "-o", f"{judge.HERE}/witness", f"{judge.HERE}/witness.c"]).returncode:
        raise SystemExit("the witness does not compile: it takes gcc and libc's static library")
    machines = judge.Machines(lambda text: print(f"# {text}", flush=True))
    began = judge.status()
    try:
        judge.swap(before)
        machines.start(count, "256M")
        machines.settle()
        print()
        show("sudo", "rmmod", "virtax_host")
        show("cat", "/sys/module/virtax_host/version")
        ran, first = processes(), machines.witnesses()
        wrong = show("sudo", "./releve", "swap", os.path.relpath(after))
        time.sleep(1)
        last = machines.witnesses()
        show("cat", "/sys/module/virtax_host/version")
        same = "the same" if processes() == ran else "NOT the same"
        bad = sum(one["still_bad"] + one["ring_bad"] for one in last)
        print(f"# the {len(ran)} machines run in {same} processes: {' '.join(map(str, ran))}")
        for name, a, b in zip(machines.ids, first, last):
            print(f"# {name}: {2 * (b['steps'] - a['steps']):,} pages read back meanwhile, "
                  f"held up {judge.longest_us(a, b) / 1000:.1f} ms at most in {(b['now'] - a['now']) / 1e9:.1f} s")
        print(f"# bad pages: {bad}", flush=True)
        return bool(wrong or bad or processes() != ran or len(ran) != count)
    finally:
        machines.clear()
        judge.put_back(began, {path: judge.build_of(path) for path in (before, after)}, lambda text: print(f"# {text}"))


if __name__ == "__main__":
    if len(sys.argv) not in (3, 4):
        raise SystemExit(__doc__)
    sys.exit(main(os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2]), *map(int, sys.argv[3:])))
