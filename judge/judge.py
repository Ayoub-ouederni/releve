# SPDX-License-Identifier: GPL-2.0
"""releve judge: does it to machines that never stop, and measures it from inside them.

Spells of the same length take turns on the same machines, under the same
load: with one relief after another, without any, without any, with, and so on.
Machines are slow for some time after they start, so nothing is measured before
each of them has gone once round all its memory. In every spell:

    every machine   runs a witness (witness.c) that never stops reading and
                    writing its memory, checks each page it reads back, and
                    notes each time it was held up;
    beside them     a machine is captured, cloned, asked something,
                    hibernated, woken, stopped and removed, over and over
                    (unless they are to be left --alone).

What a relief costs is the difference between the two kinds, and what the
relay measured itself: how long an access to memory waited at its gate.
"""
import concurrent.futures
import datetime
import glob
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
ROUNDS = 4
LONG_NS = 16 << 20    # a hold of this length or more is told on its own, with what went on then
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
        self.unanswered = 0

    def start(self, count, memory):
        self.network = self.keep("network", vx_json("network", "create", "--name", NAME)["id"])
        here = {"aarch64": "arm64", "x86_64": "x86-64"}[os.uname().machine]
        disk = self.keep("disk", vx_json("disk", "from-image", IMAGE, "--name", NAME, "--architecture", here)["id"])
        vx("disk", "wait", disk, wait=180)
        self.say(f"the first machine, {memory}, with a witness of {STILL_MIB + RING_MIB} MiB")
        first = self.keep("machine", self.create(disk, "--cpus", 1, "--memory", memory, name=f"{NAME}-0", command=IDLE))
        vx("machine", "fs", "write", first, "/witness", "--input", os.path.join(HERE, "witness"), "--mode", "755")
        vx("machine", "exec", first, "--", "sh", "-c",
           f"(setsid /witness /run/told {STILL_MIB} {RING_MIB} 1000 40 >/dev/null 2>&1 &)")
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
        """Reads its witness's file. On a host with more to do than it can, that takes more than one go."""
        until, wrong = time.monotonic() + 30, None
        while time.monotonic() < until:
            asked = time.time()
            try:
                one = told.read(vx("machine", "fs", "read", machine, "/run/told", data=True))
                # Its clock against the host's, to some ten milliseconds: it told the time while it was read.
                one["ahead"] = one["now"] / 1e9 - (asked + time.time()) / 2
                return one
            except ValueError as error:
                wrong = error
            except (Failed, subprocess.TimeoutExpired) as error:
                self.unanswered += 1
                wrong = error
            time.sleep(0.2)
        raise Failed(f"the witness in {machine}: {wrong}")

    def witnesses(self):
        with concurrent.futures.ThreadPoolExecutor(8) as many:
            return list(many.map(self.witness, self.ids))

    def settle(self, patience=90):
        """Waits until each machine has gone once round its memory; whether all have."""
        first, until = self.witnesses(), time.monotonic() + patience
        while time.monotonic() < until:
            time.sleep(1)
            if all(b["still_laps"] - a["still_laps"] > 1 for a, b in zip(first, self.witnesses())):
                return True
        return False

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
        self.machines, self.over, self.steps = machines, threading.Event(), []

    def step(self, name, what, *words):
        began, wrong, machine = time.monotonic(), None, next((word for word in words if isinstance(word, str)), None)
        try:
            return what(*words)
        except (Failed, subprocess.TimeoutExpired, ValueError) as error:
            wrong = f"{name}: {error}"
            raise
        finally:
            self.steps.append((name, began, time.monotonic(), wrong, machine))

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

    def end(self, reliefs):
        """What was done, and what of it while there were reliefs: `reliefs` says from when to when."""
        self.over.set()
        if self.ident:
            self.join()
        under = [step for step in self.steps if any(step[1] < end and step[2] > start for start, end in reliefs)]
        beside = [step for step in self.steps if step not in under]
        return {kind: {"steps": len(steps), "failed": [step[3] for step in steps if step[3]],
                       "median_ms": {name: middle([round((step[2] - step[1]) * 1000) for step in steps if step[0] == name])
                                     for name in dict.fromkeys(step[0] for step in steps)}}
                for kind, steps in (("under_reliefs", under), ("without", beside))}


def longest_us(a, b):
    """The longest a machine was held up between two looks at its witness."""
    if b["holds"] - a["holds"] <= told.HOLDS:
        return max((took for at, took in b["hold"] if at >= a["now"]), default=20000) / 1000
    return told.shortest(max(at for at in range(told.LENGTHS) if b["lengths"][at] > a["lengths"][at])) / 1000


def long_holds(before, after):
    """The longest holds of a spell: which machine, when by the host's clock, how long. Those its witness still has."""
    return [{"machine": at, "at": hold[0] / 1e9 - b["ahead"], "ms": round(hold[1] / 1e6, 1)}
            for at, (a, b) in enumerate(zip(before, after)) for hold in b["hold"] if hold[0] >= a["now"] and hold[1] >= LONG_NS]


def told_apart(holds, swaps, steps, machines, began):
    """Beside each long hold, what the host was doing then: the relief under way, how far it was, and what was done to machines."""
    wall = time.time() - time.monotonic()
    for hold in holds:
        start, end = hold["at"], hold["at"] + hold["ms"] / 1000
        for number, (since, until, _) in enumerate(swaps):
            if since + wall < end and until + wall > start:
                hold["relief"], hold["relief_began_ms_before"] = number, round((start - since - wall) * 1000)
        hold["meanwhile"] = [name + (" of this machine" if on == machines[hold["machine"]] else "")
                             for name, since, until, _, on in steps if since + wall < end and until + wall > start]
        hold["at"] = round(start - began, 3)
    return sorted(holds, key=lambda hold: -hold["ms"])


def between(before, after):
    """Two looks at every witness, one after the other. The holds of the first are let go: they weigh, on a host that is measured."""
    longest = [longest_us(a, b) for a, b in zip(before, after)]
    for one in before:
        del one["hold"]
    return before, after, longest


def spell(looks):
    """What the witnesses noted between two looks at them, for each pair of looks."""
    each = [pair for before, after, _ in looks for pair in zip(before, after)]
    lengths = [sum(b["lengths"][at] - a["lengths"][at] for a, b in each) for at in range(told.LENGTHS)]
    seconds = sum(b["now"] - a["now"] for a, b in each) / 1e9
    pages = 2 * sum(b["steps"] - a["steps"] for a, b in each)

    longer = lambda ns: sum(count for at, count in enumerate(lengths) if told.shortest(at) >= ns)
    bad = lambda one: one["still_bad"] + one["ring_bad"]
    return {"machine_seconds": round(seconds, 1), "pages_checked": pages, "pages_a_machine_second": round(pages / seconds),
            "bad_pages": sum(bad(b) - bad(a) for a, b in each),
            "longest_us": [round(max(longest[at] for _, _, longest in looks), 1) for at in range(len(looks[0][0]))],
            "holds_a_machine_second": {f"over_{us}_us": round(longer(us * 1000) / seconds, 4)
                                       for us in (32, 128, 512, 1024, 4096, 16384)},
            "still_running": all(b["steps"] > a["steps"] for a, b in each)}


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


def faults():
    """The page faults of each program that runs a machine, since it began: all of them, and those that waited for a disk."""
    seen = {}
    for name in glob.glob("/proc/[0-9]*/task/*/comm"):
        try:
            with open(name) as file:
                if not file.read().startswith("virtax-cpu-0"):
                    continue
            with open(f"/proc/{name.split('/')[2]}/stat") as file:
                minor, _, major = file.read().rpartition(")")[2].split()[7:10]
            seen[name.split("/")[2]] = int(minor) + int(major), int(major)
        except OSError:
            pass
    return seen


def meminfo():
    with open("/proc/meminfo") as file:
        return {name: int(kib) // 1024 for name, kib in re.findall(r"^(\w+):\s*(\d+)", file.read(), re.M)}


def available_mib():
    return meminfo()["MemAvailable"]


def in_use():
    """Who uses the host's memory, in MiB. What a relief lost would be the kernel's: it has nothing else."""
    now = meminfo()
    programs, files = now["AnonPages"], now["Buffers"] + now["Cached"] + now["SReclaimable"]
    return {"programs": programs, "kernel": now["MemTotal"] - now["MemFree"] - files - programs}


def settled_mib(patience=120):
    """The memory available once it stops growing: what ran the machines gives its own back some time after them."""
    most, until, still = available_mib(), time.monotonic() + patience, 0
    while time.monotonic() < until and still < 10:
        time.sleep(2)
        now = available_mib()
        most, still = (now, 0) if now > most + 8 else (most, still + 1)
    return most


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


def build_of(path):
    said = subprocess.run(["readelf", "-n", path], capture_output=True, text=True).stdout
    return next((line.split()[-1] for line in said.splitlines() if "Build ID" in line), None)


def version_of(path):
    return subprocess.run(["modinfo", "-F", "version", path], capture_output=True, text=True).stdout.strip()


def put_back(began, modules, say):
    """The host gets the release it had: the very module, or the one installed, or another build of the same release."""
    now, was = status()["loaded"], began["loaded"]
    if now["build_id"] == was["build_id"]:
        return
    installed = [began["installed"]["path"]] if (began.get("installed") or {}).get("version") == was["version"] else []
    for path in [path for path, build in modules.items() if build == was["build_id"]] + installed + \
            [path for path in modules if version_of(path) == was["version"]]:
        swap(path)
        return
    say(f"the {was['version']} this host had is not at hand: it is left with {now['version']}")


def judge(count, swaps, modules, memory, seed, out, alone=False, say=lambda text: print(text, flush=True)):
    began = status()
    if subprocess.run(["gcc", "-O2", "-static", "-o", f"{HERE}/witness", f"{HERE}/witness.c"]).returncode:
        raise Failed("the witness does not compile: it takes gcc and libc's static library")
    taints, free, used = wrong_taints(), available_mib(), in_use()
    chance = random.Random(seed)
    machines = life = look = before = None
    result = {"when": datetime.datetime.now(datetime.timezone.utc).isoformat(timespec="seconds"), "host": host(),
              "asked": {"machines": count, "swaps": swaps, "memory": memory, "seed": seed, "alone": alone}, "began": began}
    try:
        machines = Machines(say)
        machines.start(count, memory)
        with_machines = available_mib()
        holding = status()["holds"]

        say("waiting until each has gone round its memory once")
        settled = machines.settle()
        rounds = min(ROUNDS, swaps)
        say(f"{swaps} reliefs one after another in {rounds} spells, and as long without any, "
            + ("and nothing else" if alone else "with life beside them"))
        done, refused, reliefs, looks, holds, each = [], [], [], {"with": [], "without": []}, {"with": [], "without": []}, []
        faulted = {"with": [], "without": []}
        began_at = time.time()
        now = began["loaded"]["build_id"]
        life = Life(machines)
        if not alone:
            life.start()
        look = machines.witnesses()
        for at in range(rounds):
            for kind in ("with", "without") if at % 2 == 0 else ("without", "with"):
                since, touched = time.monotonic(), faults()
                if kind == "without":
                    time.sleep(reliefs[-1][1] - reliefs[-1][0])
                else:
                    for _ in range(swaps * at // rounds, swaps * (at + 1) // rounds):
                        path = chance.choice([path for path, build in modules.items() if build != now] or list(modules))
                        asked = time.monotonic()
                        try:
                            done.append(swap(path))
                            now = done[-1]["after"]["build_id"]
                            each.append((asked, time.monotonic(), done[-1]))
                        except Failed as error:
                            refused.append(str(error))
                            now = status()["loaded"]["build_id"]
                    reliefs.append((since, time.monotonic()))
                    say(f"   {len(done) + len(refused)} asked for, {len(done)} done, {len(refused)} refused")
                faulted[kind] += [(now_ - was, major - major_was) for one, (now_, major) in faults().items()
                                  for was, major_was in [touched.get(one, (now_, major))]]
                before, look = look, machines.witnesses()
                holds[kind] += long_holds(before, look)
                looks[kind].append(between(before, look))
        lasted = sum(end - start for start, end in reliefs)
        held_after = status()["holds"]
        lived = life.end(reliefs)
        holds = {kind: told_apart(found, each, life.steps, machines.ids, began_at) for kind, found in holds.items()}

    finally:
        if life and life.is_alive():
            life.end([])
        if machines:
            say("taking the machines away")
            machines.clear()
            for one in look or []:
                one.pop("hold", None)
            gone, still_used = settled_mib(), in_use()
        try:
            put_back(began, modules, say)
        except Failed as error:
            say(f"the host is not put back: {error}")

    waits = [one["gates"]["fault_longest_ns"] / 1000 for one in done]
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
        "gate_us": {"shut": [round(us, 2) for us in shut], "longest_wait": [round(us, 1) for us in waits],
                    "accesses_that_waited": sum(one["gates"]["faults_waited"] for one in done)},
        "calls_gate_ms": [round(ms, 2) for ms in calls],
        # Closed for nothing, when somebody inside did not leave in time: how often, and the longest of it.
        "gates_in_vain": {"faults_tries_more": sum(one["handover"]["faults_tries"] - 1 for one in done),
                          "faults_longest_us": round(max((one["handover"]["faults_vain_ns"] for one in done), default=0) / 1000, 1),
                          "calls_tries_more": sum(one["handover"]["calls_tries"] - 1 for one in done)},
        "calls_waited": {"calls": sum(one["gates"]["calls_waited"] for one in done),
                         "longest_ms": round(max((one["gates"]["call_longest_ns"] for one in done), default=0) / 1e6, 2)},
        "settled_first": settled, "reads_tried_again": machines.unanswered, "with": spell(looks["with"]), "without": spell(looks["without"]), "life": lived,
        "holds_over_16_ms": {kind: {"how_many": len(found), "longest": found[:100]} for kind, found in holds.items()},
        # Page faults of the programs that run the machines: a touch of a page already mapped makes none. And those that waited for a disk.
        "faults": {kind: {"all": sum(all_ for all_, _ in found), "major": sum(major for _, major in found)} for kind, found in faulted.items()},
        "memory_mib": {"held_for_machines": holding["in_memory"] >> 20, "held_after_reliefs": held_after["in_memory"] >> 20,
                       "free_before_machines": free, "free_with_machines": with_machines, "free_once_they_are_gone": gone,
                       "used_before_machines": used, "used_once_they_are_gone": still_used,
                       "put_away": {"limit": bool(holding["room"] or holding["put_away"]), "before": holding["put_away"] >> 20,
                                    "after": held_after["put_away"] >> 20, "at_reliefs": [one["handover"]["pages_away"] >> 8 for one in done]},
                       "a_relief_itself": round(max((one["handover"]["extra_kib"] for one in done), default=0) / 1024, 1)},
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
            with_["still_running"] and not result["life"]["under_reliefs"]["failed"] and not result["kernel_wrong"])


def report(result):
    host, swaps, with_, without, gate = (result[key] for key in ("host", "swaps", "with", "without", "gate_us"))
    memory, vain = result["memory_mib"], result["gates_in_vain"]
    lived, beside = result["life"]["under_reliefs"], result["life"]["without"]
    rate = lambda spell, us: spell["holds_a_machine_second"][f"over_{us}_us"]
    lines = [
        "", f"{host['processor'] or host['machine']}, {host['cpus']} processors, {host['memory_gib']} GiB, "
            f"Linux {host['kernel']}, " + ("bare metal" if host["bare_metal"] else f"NESTED in {host['virtualization']}"),
        f"{result['asked']['machines']} machines running throughout, {memory['held_for_machines']} MiB held for them, {memory['held_after_reliefs']} at the end",
        "",
        f"  reliefs done                       {swaps['done']} of {swaps['asked']}, in {swaps['seconds']:.0f} s, {len(swaps['hops'])} different hops",
        f"  regions written in another shape   {swaps['regions_written_anew']}",
        f"  memory a relief takes for itself   {memory['a_relief_itself']} MiB, while it lasts",
        *(f"  the host without machines, {who:8} {memory['used_before_machines'][who]} MiB before, {memory['used_once_they_are_gone'][who]} MiB after"
          for who in ("kernel", "programs")),
        f"  pages read back and checked        {with_['pages_checked']:,}, {with_['bad_pages']} bad",
        f"  page faults of their programs      {result['faults']['with']['all']:,} under reliefs, {result['faults']['without']['all']:,} without",
        *([f"  memory on disk meanwhile           {min(memory['put_away']['at_reliefs'], default=0)} to {max(memory['put_away']['at_reliefs'], default=0)} MiB"]
          if memory["put_away"]["limit"] else []),
        f"  captures, clones, hibernations...  {lived['steps']} steps under reliefs, {len(lived['failed'])} failed",
        f"  kernel warnings                    {', '.join(result['kernel_wrong']) or 'none'}"]
    if swaps["done"]:
        lines += [
            f"  gate to memory shut                {middle(gate['shut']):.1f} us median, {max(gate['shut']):.1f} us most",
            f"  longest wait of an access there    {middle(gate['longest_wait']):.1f} us median of the reliefs, {max(gate['longest_wait']):.1f} us most",
            f"  shut for nothing, and tried again  {vain['faults_tries_more']} times, {vain['faults_longest_us']:.1f} us at most",
            f"  gate to the worker's calls shut    {middle(result['calls_gate_ms']):.2f} ms median, {max(result['calls_gate_ms']):.1f} ms most",
            f"  longest wait of a call there       {result['calls_waited']['longest_ms']:.1f} ms, of {result['calls_waited']['calls']} that waited"]
    lines += [
        "", "  seen from inside the machines        with reliefs    without",
        f"  pages a machine checks a second    {with_['pages_a_machine_second']:12,} {without['pages_a_machine_second']:12,}",
        f"  longest a machine was held up      {max(with_['longest_us']) / 1000:9.2f} ms {max(without['longest_us']) / 1000:9.2f} ms",
        f"  the same, median of the machines   {middle(with_['longest_us']) / 1000:9.2f} ms {middle(without['longest_us']) / 1000:9.2f} ms"]
    lines += [f"  holds over {us / 1024:g} ms, each second    {rate(with_, us):12.3f} {rate(without, us):12.3f}" for us in (512, 1024, 4096, 16384)]
    for kind, found in result["holds_over_16_ms"].items():
        for hold in found["longest"][:3]:
            lines += [f"    {hold['ms']:.0f} ms {kind} reliefs, in machine {hold['machine']}"
                      + (f", {hold['relief_began_ms_before']} ms after one began" if "relief" in hold else "")
                      + (f", during: {', '.join(hold['meanwhile'])}" if hold["meanwhile"] else "")]
    if not result["settled_first"]:
        lines += ["  (the machines were still slow from their start when this began)"]
    lines += ["", "  everything held" if right(result) else "  NOT everything held: see the file"]
    lines += [f"    refused: {one}" for one in swaps["refused"][:5]] + [f"    failed: {one}" for one in lived["failed"][:5]]
    lines += [f"    failed without reliefs: {one}" for one in beside["failed"][:5]]
    return "\n".join(lines)
