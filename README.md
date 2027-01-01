# Relève

*Relève de la garde: the changing of the guard.*

**Change `virtax_host.ko`, the kernel module that holds every machine's memory,
under running Virtax machines. Nothing is stopped, nothing is paused, and the
module keeps its name.**

In kernel terms: a live upgrade of an out-of-tree module that owns the memory of
running VMs. A second module swaps `f_op` and `vm_ops` for its own while they are
in use, proves by the tasks' stacks, as livepatch does, that nobody is left in
the old code, then hands the state over, converting it when two releases lay it
out differently.

```console
$ sudo rmmod virtax_host
rmmod: ERROR: Module virtax_host is in use

$ sudo ./releve swap modules/0.1.30/virtax_host.ko
the relay stands before 0.1.22: 11 files, 21 mappings; 803 tasks looked at, none is in it by another way
0.1.30 is loaded as virtax_host, from modules/0.1.30/virtax_host.ko
10 memories, 10 regions, 11 layers handed over, 10 regions written anew; the machines' gate was shut 24 us
0.1.22 is unloaded, the relay is gone; virtax_host is 0.1.30 (953da16b95fc), 392 ms in all
```

![Ten running machines, and the module changed under them](docs/live.png)

*Ten machines on a real server, a line each, filmed from
[`judge/live.py`](judge/live.py): blue while their memory was 0.1.22's, orange once
it was 0.1.30's. A bar is what a machine did in a tenth of a second.*

## Why

Virtax keeps guest memory in a kernel module of its own. That is what makes a
clone share its parent's memory, and it is also why the module cannot be
replaced while a machine runs: every mapping and every open file points into it.
On a cluster, `virtax-install up` drains the worker first. On one server, it
says no:

> the cluster's only worker has to change and runs machines, which have nowhere to
> move […] first: stop or hibernate its machines

It changes often: each release from 0.1.24 to 0.1.28, five in three days of
December, had another source for it. (0.1.29 and 0.1.30 have 0.1.28's.)

Some words, as they are used here: a **relief** is one such change. The **relay**
is the second module, loaded while it lasts. A **gate** is where the relay can
make callers wait. **Regions**, **layers** and **chains** are virtax_host's own:
what a machine maps, a frozen set of pages clones share, and the layers one
region reads through. **Put away** is virtax's word for pages it moved to a file
on disk to stay under a memory limit.

## What was there before, and what is new here

**[Vmem](https://arxiv.org/abs/2511.09961) (Alibaba Cloud, November 2025) did
this first**, and in production: a module that owns the memory of running
machines, replaced under them by swapping `vm_ops` and file operations, in about
2 µs. If you know that paper, you know the central gesture of this one.

Vmem is built for it from the start: a fixed front module, a list of its own
mappings, spare fields in its structures. Its memory is reserved and does not
change while a machine runs, and its authors rule out converting structures
between versions as "costly and impractical". Relève starts from the other end:

| | Vmem | Relève |
|---|---|---|
| the module | written to be replaced | the official `.ko` files, byte for byte, which know nothing of it |
| memory meanwhile | reserved, fixed | faulted in, copied on write, frozen, merged, put away on disk |
| shared layers between clones | | still shared after |
| pages in the put-away file | | stay on disk, change owner |
| structures of another shape | ruled out | converted, both ways (0.1.22 ↔ 0.1.24 and later) |
| the new module says no | | machines go back to the old one |

Changing a kernel's running state is an old subject, from
[Swift et al.'s drivers](https://pages.cs.wisc.edu/~swift/papers/live-update.pdf)
to [Plugsched](https://github.com/aliyun/plugsched), livepatch and the
[Live Update Orchestrator](https://docs.kernel.org/core-api/liveupdate.html). We
found nobody converting the structures of a module that owns running machines'
memory. We may simply not have seen it.

## Try it

It takes:

- a server that runs Virtax ([one is enough](https://docs.virtax.dev/setup/one-server)),
  on x86-64 or arm64, with one of the releases known here: 0.1.22, 0.1.24 to
  0.1.30. `./releve status` says which is loaded.
- a kernel that takes unsigned modules (Secure Boot off) and was built with
  `CONFIG_KALLSYMS_ALL`, as Debian's, Ubuntu's and Fedora's are; and its headers.
- `make`, `gcc`, `dpkg-deb` and `sudo`. For the measures, also libc's static
  library, `readelf`, `sudo` without a password, and `vx` set up (`VIRTAX_API`,
  `VIRTAX_API_KEY`).

```sh
make -C carry                 # the relay, for the running kernel
./releve fetch                # official releases of the module, checked and built, in modules/
sudo ./releve status
sudo ./releve swap modules/0.1.30/virtax_host.ko
```

It is refused, with everything as before, when something is not as it must be; and
`sudo ./releve recover` ends one that was cut short.

Then the measures. They make their own machines and take them away, but **the
module they change is the host's**: it goes down to 0.1.22 and up again under
whatever machines are there, and the release the host had is put back at the end.
Run them as the user whose `vx` works:

```sh
judge/live.py                                                              # ten machines, watched live while you change it
judge/one.py modules/0.1.22/virtax_host.ko modules/0.1.30/virtax_host.ko   # one relief under four machines, shown
./releve judge --machines 10 --swaps 100                                   # a hundred under ten, measured
```

The last starts one machine and nine clones of it. In each, a small program never
stops reading, checking and writing its memory, and notes every time it was held
up. Then come a hundred reliefs, between random releases, while machines beside
them are captured, cloned, hibernated and woken. They come in four spells, in
turns with four as long without a relief, to have something to compare with.

On a fresh server without Virtax, `judge/on_this_server.sh` installs it as its
documentation says, then does all of the above.

## Results

### On a real server

Bare metal: an Intel Xeon E5-1620 v4, 8 processors, 32 GB, rented for the morning
of 1 January; Ubuntu's Linux 7.0, and Virtax installed as its documentation says,
by [`judge/on_this_server.sh`](judge/on_this_server.sh). Each column is a hundred
reliefs, one after another, under machines that never stop:

|  | 10 machines, nothing else | 10 machines | 10 machines | 40 machines | 40 machines |
|---|---|---|---|---|---|
| reliefs done | 100 of 100, in 56 s | 100 of 100, in 62 s | 100 of 100, in 60 s | 100 of 100, in 83 s | 100 of 100, in 82 s |
| pages read back and checked under them | 38,860,080, none bad | 43,067,392, none bad | 41,444,960, none bad | 222,921,708, none bad | 230,311,446, none bad |
| captures, clones, hibernations meanwhile | none asked for | 194 steps, none failed | 136 steps, none failed | 233 steps, none failed | 162 steps, none failed |
| the same, without reliefs | none asked for | 166 steps, none failed | 125 steps, none failed | 244 steps, none failed | 180 steps, none failed |
| machines' gate to memory shut, median and most | 2.3 us, 45 us | 2.3 us, 40 us | 2.2 us, 33 us | 2.8 us, 175 us | 2.7 us, 246 us |
| accesses that had to wait for it | none | 8, 38 us at most | 2, 18 us at most | 6, 2.3 ms at most | 5, 424 us at most |
| gate to the worker's calls shut, median and most | 0.34 ms, 1.2 ms | 0.34 ms, 1.6 ms | 0.34 ms, 1.5 ms | 0.38 ms, 1.6 ms | 0.37 ms, 1.6 ms |
| memory a relief takes for itself | 0.5 MiB | 0.5 MiB | 0.5 MiB | 1.0 MiB | 1.0 MiB |

Seen from inside the machines, against as long without a relief:

| with reliefs / without | 10 machines, nothing else | 10 machines | 10 machines | 40 machines | 40 machines |
|---|---|---|---|---|---|
| longest a machine was held up | 3.1 ms / 5.6 ms | 9.1 ms / 8.0 ms | 8.1 ms / 6.6 ms | 25.2 ms / 21.3 ms | 19.8 ms / 19.8 ms |
| the same, median of the machines | 2.2 ms / 2.5 ms | 5.3 ms / 5.0 ms | 6.9 ms / 4.3 ms | 12.0 ms / 10.4 ms | 11.3 ms / 9.8 ms |
| holds over 1 ms, for each second of a machine | 0.10 / 0.07 | 1.56 / 1.15 | 1.11 / 0.81 | 21.49 / 16.57 | 14.14 / 12.16 |
| holds over 4 ms | 0.00 / 0.00 | 0.03 / 0.03 | 0.04 / 0.02 | 0.93 / 0.61 | 0.56 / 0.35 |
| holds over 16 ms | 0.00 / 0.00 | 0.00 / 0.00 | 0.00 / 0.00 | 0.00 / 0.00 | 0.00 / 0.00 |
| pages a machine checks a second | 68,973 / 68,075 | 68,747 / 68,504 | 68,923 / 68,385 | 62,157 / 63,714 | 64,410 / 65,224 |

**With nothing else on the server, a relief does not lengthen the longest pause**:
over a hundred of them the longest a machine was held up was 3.1 ms, and over as
long without, 5.6. With captures, clones and hibernations beside them, ten machines
see pauses of 7 to 9 ms with reliefs and without. What shows is among the shorter
ones: holds over a millisecond come 1.1 to 1.6 times a second, rather than 0.8 to
1.1. No work is lost with ten machines, and 1 to 2% with forty, which leave no
processor idle.

**Two long holds are not in this table.** Six measures were made before these, and in the
two with forty machines one machine was held up once, for 129 ms and for 542. Our
witness inside the machine then wrote its notes to a file on the machine's disk.
Since it keeps them in memory, no hold has reached 26 ms in five measures, two of
them with forty machines. So we think that the disk held up the witness and not
the relief the machine, but we did not catch it in the act. Those six are in
[`results/`](results) with the rest.

### On virtual servers, where anyone can run it again

[The workflow](.github/workflows/judge.yml) does the same on a fork, for free. Virtax's
machines are then virtual machines inside a virtual machine, slower and noisier.
With the relay as it is now and ten machines:

| | x86-64, GitHub's runners, five times | arm64, a virtual machine on a Mac, twice |
|---|---|---|
| reliefs done | 500 of 500 | 200 of 200 |
| pages read back and checked under them | 157,472,918, none bad | 17,895,098, none bad |
| captures, clones, hibernations, with reliefs and without | 2,070 steps, none failed | 96 steps, **2 failed**, one with and one without |
| machines' gate to memory shut, median and most | 1.5 to 2.4 us, 49 us | 2.8 and 2.9 us, 4.2 ms |
| longest a machine was held up, with reliefs / without | 106 / 91, 164 / 178, 121 / 120, 168 / 144 and 169 / 69 ms | 1,382 / 485 and 1,301 / 333 ms |
| work lost, with a relief every 0.7 s | 4 to 8% | 27% and 35% |

The last of the five also told what went on during each long hold. All those over
56 ms, with reliefs and without, were of a machine that was being captured just then.
Whether a relief makes them longer, five measures do not settle.

**The Mac's figures are the worse ones, and were taken on a Mac busy with other
work.** One thing there is not explained: its machines sometimes all but stop, and
do not answer Virtax for up to a minute. That is the step that failed, once with
reliefs and once without. It also came in a virtual machine started afresh, where
the relay had never been loaded. The Mac was short of memory then and had
compressed half of the virtual machine's: we suspect that and have not shown it,
and we have too few runs to say that reliefs do not make it likelier. It never
came on x86-64, on GitHub's runners or on the real server.

### In all

2,800 reliefs under running machines, 1,100 of them on bare metal; 1,560 million pages
checked under them, none bad. Every measure is in [`results/`](results) with every figure.
**boxd's own test suite, 106 tests, with the module changed under it all along**: on
GitHub's runners and with 0.1.30, all 106 passed under 427 reliefs, then 105 under 430. The
one that failed needs something to last 20 ms there, and fails at times without
reliefs as well. On the real server we ran it once, and 103 passed: one failure is
the pair of releases we had chosen, one comes without reliefs too, and **one is
most likely ours**: a call of the worker's waited 80 ms behind a much longer one,
as the [limits](#limits) say it can. [What failed, and why](results/official-suite.md).

## How it works

A small module, the relay, stands for half a second between the machines and
`virtax_host`: a stand-in at the door while the keys change hands.

1. **Adopt.** Every pointer into the module (open files, mappings, devices) is
   led to the relay, while in use.
2. **Prove.** Each task of the system is looked at until it has been seen once
   with no return address into the old module. No `stop_machine`.
3. **Rename and load.** The old module gives up its name, and the new one is
   loaded under it with a plain `insmod`.
4. **Hand over.** Worker calls wait for about half a millisecond, machines run on.
   Then faults wait for a few microseconds, while lists, counts and one pointer
   move. Structures of another shape were written beforehand.
5. **Probation.** The new module is given its orders again and asked what it
   holds, by its own ABI. If it refuses, everything goes back.
6. **Leave.** Pointers lead straight to the new module, the proof is made again,
   and the old module and the relay are unloaded.

[docs/how-it-works.md](docs/how-it-works.md) has the whole of it, with what
undoes each step and where it could still be wrong.

It uses Virtax from underneath: its regions, layers, chains and put-away file as
they are in memory, its ABI (`held`, `put_away`, `regions`) to check the result,
and `vx` for the machines the measures run on.

## Tests

| what is claimed | how it is checked |
|---|---|
| every hop keeps every page | [`tests/hops.sh`](tests/hops.sh): the 56 hops between eight releases, looked at page by page |
| the tests are not blind | [`tests/blind.sh`](tests/blind.sh): the relay gets one thing wrong on purpose, four times; each must be seen |
| nobody is left in the old code | [`tests/blocked.py`](tests/blocked.py): a fault and a call stopped *inside* the old module with the authors' own test hooks; the relief must be refused, then succeed. Again with the kernel's function_graph tracer on, which hides return addresses |
| a busy server does not stop it | [`tests/busy.sh`](tests/busy.sh): a task that never gives its processor up, in a program, in the kernel, in a guest |
| each step can be undone | [`tests/refusals.sh`](tests/refusals.sh), and [`tests/real_refusal.sh`](tests/real_refusal.sh), where 0.1.28 really refuses a state 0.1.27 accepts |
| the memory limit holds | [`tests/limit.py`](tests/limit.py): reliefs while a program writes far more than the limit, as fast as it can; and [`tests/slow_disk.sh`](tests/slow_disk.sh), the same on a disk slowed on purpose, as the put-away file fills up, and with far more in memory than the limit |
| it can be killed | [`tests/killed.sh`](tests/killed.sh): `kill -9` at a random moment, then `releve recover` |
| the new module is as good as new | [`tests/official_suite.sh`](tests/official_suite.sh): the authors' own suite, with reliefs under it all along |
| nothing old is used after | [`tests/on_debug_kernel.sh`](tests/on_debug_kernel.sh): the same on a KASAN kernel |

## Limits

- It replaces the module, not the whole of a release. `virtax-install up` still
  refuses a single server that carries machines.
- Known releases only: 0.1.22 and 0.1.24 to 0.1.30. Another is refused before
  anything is done.
- Linux 7.0 only, on eight processors at most, with one socket: no other kernel
  and no larger machine has been tried.
- A relief takes half a second, but begins with a wait of the kernel's own
  (`synchronize_rcu_tasks`), which a program busy with nothing but long system
  calls can make last tens of seconds. Machines run on meanwhile.
- A relief that meets a long call of the worker's (a layer of hundreds of MiB given
  up, say) can make its other calls wait. Under boxd's own suite, in five runs and 2,068
  reliefs, a call waited over 50 ms in 52 of them: 142 ms at the most, and once 400.
  Machines' touches of their memory wait at another gate: 14 ms at the most there.
- A machine stuck in a fault (the put-away file is full, and it waits for room)
  makes the relief refused, not forced.
- With a put-away limit, machines may hold 16 MiB more than it (64 at the most)
  for the last moment of a hand-over, and one that writes faster than the disk is
  held up a little longer. When the put-away file has no room for that, the
  relief is refused.
- `/sys/module/virtax_host` is missing for a few milliseconds while the name
  changes hands. `/dev/virtax-*` never is.
- It is a hackathon project that writes into the internals of a running kernel.
  Try it on a server you can restart.

## Adding a release

`layouts/make.py` reads the packages of all the releases and writes
`carry/layouts.h` anew; the version goes in `KNOWN`, in `releve`. A release with
the same structures and variables, such as 0.1.30, which came out on the last
day but one of the hackathon, needs no more. A structure
other than `Region` that changes stops `make.py`. A new variable is refused by
the relay until `carry/carry.h` says what it is: moved, empty when the gates are
shut, or each module's own.

## What was made during the hackathon

All of this repository, between 30 December 2026 and 2 January 2027. The Virtax
modules and tests it works on are [boxd's](https://github.com/boxd-sh/virtax);
they are fetched, not copied here. Generated from their packages:
`carry/layouts.h`, field offsets only.

GPL-2.0, as the kernel's symbols it uses ask for.
