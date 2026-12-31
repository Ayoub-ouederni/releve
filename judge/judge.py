# SPDX-License-Identifier: GPL-2.0
"""releve judge: does it to machines that never stop, and measures it from inside them.

Two spells of the same length on the same machines, under the same load, the
one without a relief and the other with one after another. In both:

    every machine   runs a witness (witness.c) that never stops reading and
                    writing its memory, checks each page it reads back, and
                    notes each time it was held up;
    beside them     a machine is captured, cloned, asked something,
                    hibernated, woken, stopped and removed, over and over.

What a relief costs is the difference between the two spells, and what the
relay measured itself: how long an access to memory waited at its gate.
"""
import concurrent.futures
import datetime
import json
import os
import random
import re
import subprocess
import sys
import threading
import time

import told

HERE = os.path.dirname(os.path.realpath(__file__))
RELEVE = os.path.join(HERE, "..", "releve")
IMAGE, NAME = "docker.io/library/busybox:1.37", "releve-judge"
STILL_MIB, RING_MIB = 64, 32
# Its command ends when it is asked to, so that stopping a machine takes no wait.
IDLE = ["sh", "-c", "trap exit TERM; while :; do sleep 3600 & wait; done"]
# What a kernel's taint says when something went wrong in it, and not when a module is only from elsewhere.
WRONG_TAINTS = {4: "machine check", 5: "bad page", 7: "oops", 9: "warning", 14: "lockup"}


class Failed(Exception):
    pass


def as_root(*words):
    return list(words) if os.geteuid() == 0 else ["sudo", *words]


def vx(*words, wait=60, data=False):
    done = subprocess.run(["vx", *map(str, words)], capture_output=True, timeout=wait)
    if done.returncode:
        raise Failed(f"vx {' '.join(map(str, words[:3]))}: {(done.stderr or done.stdout).decode(errors='replace').strip()[-300:]}")
    return done.stdout if data else done.stdout.decode()


def vx_json(*words, wait=60):
    text = vx(*words, "--json", wait=wait)
    return json.loads(text[text.index("{"):])


class Machines:
    def __init__(self, say):
        self.say, self.ids, self.made = say, [], {"machine": [], "point": [], "disk": [], "network": []}

    def start(self, count, memory):
        self.network = self.keep("network", vx_json("network", "create", "--name", NAME)["id"])
        here = {"aarch64": "arm64", "x86_64": "x86-64"}[os.uname().machine]
        disk = self.keep("disk", vx_json("disk", "from-image", IMAGE, "--name", NAME, "--architecture", here)["id"])
        vx("disk", "wait", disk, wait=180)
        self.say(f"the first machine, {memory}, with a witness of {STILL_MIB + RING_MIB} MiB")
        first = self.keep("machine", self.create(disk, "--cpus", 1, "--memory", memory, name=f"{NAME}-0", command=IDLE))
        vx("machine", "fs", "write", first, "/witness", "--input", os.path.join(HERE, "witness"), "--mode", "755")
        vx("machine", "exec", first, "--", "sh", "-c",
           f"(setsid /witness /told {STILL_MIB} {RING_MIB} 1000 40 >/dev/null 2>&1 &)")
        time.sleep(2)
        self.point, self.boot = self.capture(first)
        self.keep("point", self.point)
        self.ids = [first]
        self.say(f"{count - 1} clones of it, running, each on the same frozen memory")
        with concurrent.futures.ThreadPoolExecutor(4) as many:
            self.ids += many.map(lambda at: self.clone(f"{NAME}-{at}"), range(1, count))

    def keep(self, kind, name):
        self.made[kind].append(name)
        return name

    def create(self, disk, *words, name, command=()):
        after = ["--", *command] if command else []
        text = vx("machine", "create", disk, *words, "--name", name, "--net", f"eth0={self.network}", "--wait",
                  "--json", *after, wait=120)
        return json.loads(text[text.index("{"):])["id"]

    def capture(self, machine):
        point = vx_json("machine", "capture", machine, "--name", NAME)["id"]
        vx("point", "wait", point)
        return point, next(d["disk"] for d in vx_json("point", "get", point)["disks"] if d["name"] == "boot")

    def clone(self, name, point=None, boot=None):
        disk = vx_json("disk", "copy", boot or self.boot, "--name", name)["id"]
        self.keep("disk", disk)
        return self.keep("machine", self.create(disk, "--point", point or self.point, name=name))

    def witness(self, machine):
        for _ in range(20):
            try:
                return told.read(vx("machine", "fs", "read", machine, "/told", data=True))
            except ValueError:
                time.sleep(0.2)
        raise Failed(f"{machine} has no witness")

    def witnesses(self):
        with concurrent.futures.ThreadPoolExecutor(8) as many:
            return list(many.map(self.witness, self.ids))

    def remove(self, machine):
        vx("machine", "stop", machine, "--wait")
        vx("machine", "remove", machine, "--disks=all")
        self.made["machine"].remove(machine)

    def clear(self):
        """Takes away what was made here, and nothing else."""
        def gone(kind, words, name):
            try:
                if kind == "machine":
                    return self.remove(name)
                vx(kind, "remove", name, *words)
            except (Failed, subprocess.TimeoutExpired):
                pass
        with concurrent.futures.ThreadPoolExecutor(8) as many:
            for kind in ("machine", "point", "disk", "network"):
                list(many.map(lambda name: gone(kind, (), name), list(self.made[kind])))


class Life(threading.Thread):
    """What a host does all day, once after the other, until it is told to stop."""

    def __init__(self, machines):
        super().__init__(daemon=True)
        self.machines, self.over, self.took, self.failed = machines, threading.Event(), {}, []

    def step(self, name, what, *words):
        began = time.monotonic()
        try:
            return what(*words)
        except (Failed, subprocess.TimeoutExpired, ValueError) as error:
            self.failed.append(f"{name}: {error}")
            raise
        finally:
            self.took.setdefault(name, []).append(round((time.monotonic() - began) * 1000))

    def advances(self, machine):
        before = self.machines.witness(machine)
        time.sleep(0.3)
        after = self.machines.witness(machine)
        if after["steps"] <= before["steps"] or after["still_bad"] + after["ring_bad"]:
            raise Failed(f"the witness in {machine} is not well: {after['still_bad'] + after['ring_bad']} bad pages")

    def run(self):
        machines, rounds = self.machines, 0
        while not self.over.is_set():
            rounds += 1
            clone = None
            try:
                source = machines.ids[rounds % len(machines.ids)]
                point, boot = self.step("capture", machines.capture, source)
                machines.keep("point", point)
                clone = self.step("clone", machines.clone, f"{NAME}-life", point, boot)
                self.step("ask", lambda: vx("machine", "exec", clone, "--", "true"))
                self.step("its memory", self.advances, clone)
                self.step("hibernate", lambda: vx("machine", "hibernate", clone, "--wait"))
                self.step("wake", lambda: vx("machine", "wake", clone, "--wait"))
                self.step("its memory", self.advances, clone)
                self.step("remove", machines.remove, clone)
                clone = None
                self.step("remove the point", lambda: vx("point", "remove", point))
                machines.made["point"].remove(point)
            except (Failed, subprocess.TimeoutExpired, ValueError):
                continue

    def end(self):
        self.over.set()
        self.join()
        return {"steps": sum(map(len, self.took.values())), "failed": self.failed,
                "median_ms": {name: sorted(took)[len(took) // 2] for name, took in self.took.items()},
                "times": {name: len(took) for name, took in self.took.items()}}


def spell(before, after):
    """What the witnesses noted between two looks at them."""
    lengths = [sum(b["lengths"][at] - a["lengths"][at] for a, b in zip(before, after)) for at in range(told.LENGTHS)]
    seconds = sum(b["now"] - a["now"] for a, b in zip(before, after)) / 1e9
    longest = []
    for a, b in zip(before, after):
        exact = [took for at, took in b["hold"] if at >= a["now"]] if b["holds"] - a["holds"] <= told.HOLDS else []
        most = max((at for at in range(told.LENGTHS) if b["lengths"][at] > a["lengths"][at]), default=None)
        longest.append(max(exact) / 1000 if exact else told.shortest(most) / 1000 if most is not None else 20.0)
    longer = lambda ns: sum(count for at, count in enumerate(lengths) if told.shortest(at) >= ns)
    return {"machine_seconds": round(seconds, 1), "pages_checked": 2 * sum(b["steps"] - a["steps"] for a, b in zip(before, after)),
            "bad_pages": sum(b["still_bad"] + b["ring_bad"] for b in after),
            "longest_us": [round(one, 1) for one in longest],
            "holds_a_machine_second": {f"over_{us}_us": round(longer(us * 1000) / seconds, 4)
                                       for us in (32, 128, 512, 1024, 4096, 16384)},
            "still_running": all(b["steps"] > a["steps"] for a, b in zip(before, after))}


def middle(values):
    return sorted(values)[len(values) // 2]


def host():
    def first(path, pattern):
        with open(path) as file:
            return next(iter(re.findall(pattern, file.read(), re.M)), None)
    virtual = subprocess.run(["systemd-detect-virt", "--vm"], capture_output=True, text=True).stdout.strip()
    return {"kernel": os.uname().release, "machine": os.uname().machine, "cpus": os.cpu_count(),
            "processor": first("/proc/cpuinfo", r"^model name\s*:\s*(.*)$"),
            "memory_gib": round(int(first("/proc/meminfo", r"^MemTotal:\s*(\d+)")) / 2**20, 1),
            "bare_metal": virtual in ("", "none"), "virtualization": virtual or "none"}


def available_mib():
    with open("/proc/meminfo") as file:
        return int(re.search(r"MemAvailable:\s*(\d+)", file.read())[1]) // 1024


def wrong_taints():
    with open("/proc/sys/kernel/tainted") as file:
        taint = int(file.read())
    return {name for bit, name in WRONG_TAINTS.items() if taint >> bit & 1}


def status():
    return json.loads(subprocess.run(as_root(RELEVE, "status", "--json"), capture_output=True, text=True, check=True).stdout)


def swap(module):
    done = subprocess.run(as_root(RELEVE, "swap", "--json", module), capture_output=True, text=True)
    if done.returncode:
        raise Failed(done.stderr.strip().splitlines()[-1])
    return json.loads(done.stdout)


def judge(count, swaps, modules, memory, seed, out, say=lambda text: print(text, flush=True)):
    began = status()
    if subprocess.run(["gcc", "-O2", "-static", "-o", f"{HERE}/witness", f"{HERE}/witness.c"]).returncode:
        raise Failed("the witness does not compile: it takes gcc and libc's static library")
    taints, free = wrong_taints(), available_mib()
    chance = random.Random(seed)
    machines = None
    result = {"when": datetime.datetime.now(datetime.timezone.utc).isoformat(timespec="seconds"), "host": host(),
              "asked": {"machines": count, "swaps": swaps, "memory": memory, "seed": seed}, "began": began}
    try:
        machines = Machines(say)
        machines.start(count, memory)
        with_machines = available_mib()
        holding = status()["holds"]

        say(f"spell 1, {swaps} reliefs one after another, with life beside them")
        first = machines.witnesses()
        life = Life(machines)
        life.start()
        since, done, refused = time.monotonic(), [], []
        now = began["loaded"]["build_id"]
        for at in range(swaps):
            path = chance.choice([path for path, build in modules.items() if build != now] or list(modules))
            try:
                done.append(swap(path))
                now = done[-1]["after"]["build_id"]
            except Failed as error:
                refused.append(str(error))
                now = status()["loaded"]["build_id"]
            if (at + 1) % max(1, swaps // 10) == 0:
                say(f"   {at + 1} asked for, {len(done)} done, {len(refused)} refused")
        lasted = time.monotonic() - since
        lived = life.end()
        second = machines.witnesses()
        after = available_mib()

        say(f"spell 2, the same {lasted:.0f} s without any")
        third = machines.witnesses()
        life = Life(machines)
        life.start()
        time.sleep(lasted)
        lived_without = life.end()
        fourth = machines.witnesses()

        if done and began["loaded"]["build_id"] in modules.values() and now != began["loaded"]["build_id"]:
            swap(next(path for path, build in modules.items() if build == began["loaded"]["build_id"]))
    finally:
        if machines:
            say("taking the machines away")
            machines.clear()

    faults = [one["gates"]["fault_longest_ns"] / 1000 for one in done]
    shut = [one["handover"]["faults_shut_ns"] / 1000 for one in done]
    calls = [one["handover"]["calls_shut_us"] / 1000 for one in done]
    hops = {}
    for one in done:
        hop = f"{one['before']['version']} -> {one['after']['version']}"
        hops[hop] = hops.get(hop, 0) + 1
    result.update({
        "swaps": {"asked": swaps, "done": len(done), "refused": refused, "seconds": round(lasted, 1), "hops": hops,
                  "regions_written_anew": sum(one["handover"]["reshaped"] for one in done),
                  "whole_ms": [one["times"]["whole_ms"] for one in done]},
        "gate_us": {"shut": [round(us, 2) for us in shut], "longest_wait": [round(us, 1) for us in faults],
                    "accesses_that_waited": sum(one["gates"]["faults_waited"] for one in done)},
        "calls_gate_ms": [round(ms, 2) for ms in calls],
        "with": {**spell(first, second), "life": lived}, "without": {**spell(third, fourth), "life": lived_without},
        "memory_mib": {"held_for_machines": holding["in_memory"] >> 20, "free_before": free,
                       "free_with_machines": with_machines, "free_after_swaps": after},
        "kernel_wrong": sorted(wrong_taints() - taints), "ended": status()})
    os.makedirs(out, exist_ok=True)
    stamp = result["when"][:16].replace(":", "")
    path = os.path.join(out, f"{'metal' if result['host']['bare_metal'] else 'nested'}-{result['host']['machine']}-{stamp}.json")
    with open(path, "w") as file:
        json.dump(result, file, indent=1)
    say(report(result))
    say(f"every figure: {os.path.relpath(path)}")
    return right(result)


def right(result):
    with_, without = result["with"], result["without"]
    return (not result["swaps"]["refused"] and not with_["bad_pages"] and not without["bad_pages"] and
            with_["still_running"] and not with_["life"]["failed"] and not result["kernel_wrong"])


def report(result):
    host, swaps, with_, without, gate = (result[key] for key in ("host", "swaps", "with", "without", "gate_us"))
    rate = lambda spell, us: spell["holds_a_machine_second"][f"over_{us}_us"]
    lines = [
        "", f"{host['processor'] or host['machine']}, {host['cpus']} processors, {host['memory_gib']} GiB, "
            f"Linux {host['kernel']}, " + ("bare metal" if host["bare_metal"] else f"NESTED in {host['virtualization']}"),
        f"{result['asked']['machines']} machines running throughout, {result['memory_mib']['held_for_machines']} MiB held for them",
        "",
        f"  reliefs done                       {swaps['done']} of {swaps['asked']}, in {swaps['seconds']:.0f} s, {len(swaps['hops'])} different hops",
        f"  regions written in another shape   {swaps['regions_written_anew']}",
        f"  host memory left, before and after {result['memory_mib']['free_with_machines']} MiB, {result['memory_mib']['free_after_swaps']} MiB",
        f"  pages read back and checked        {with_['pages_checked']:,}, {with_['bad_pages']} bad",
        f"  captures, clones, hibernations...  {with_['life']['steps']} steps, {len(with_['life']['failed'])} failed",
        f"  kernel warnings                    {', '.join(result['kernel_wrong']) or 'none'}"]
    if swaps["done"]:
        lines += [
            f"  gate to memory shut                {middle(gate['shut']):.1f} us median, {max(gate['shut']):.1f} us most",
            f"  longest wait of an access there    {middle(gate['longest_wait']):.1f} us median of the reliefs, {max(gate['longest_wait']):.1f} us most",
            f"  gate to the worker's calls shut    {middle(result['calls_gate_ms']):.2f} ms median, {max(result['calls_gate_ms']):.1f} ms most"]
    lines += [
        "", "  seen from inside the machines        with reliefs    without",
        f"  longest a machine was held up      {max(with_['longest_us']) / 1000:9.2f} ms {max(without['longest_us']) / 1000:9.2f} ms",
        f"  the same, median of the machines   {middle(with_['longest_us']) / 1000:9.2f} ms {middle(without['longest_us']) / 1000:9.2f} ms"]
    lines += [f"  holds over {us / 1024:g} ms, each second    {rate(with_, us):12.3f} {rate(without, us):12.3f}" for us in (512, 1024, 4096, 16384)]
    lines += ["", "  everything held" if right(result) else "  NOT everything held: see the file"]
    lines += [f"    refused: {one}" for one in swaps["refused"][:5]] + [f"    failed: {one}" for one in with_["life"]["failed"][:5]]
    lines += [f"    failed without reliefs: {one}" for one in without["life"]["failed"][:5]]
    return "\n".join(lines)
