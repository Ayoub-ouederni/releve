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

A hundred reliefs under ten running machines, between random releases, on four
occasions with the relay as it is now. **None of them on bare metal**: Virtax's
machines are then virtual machines inside a virtual machine, slower and noisier
than on a server.

| | x86-64, GitHub runner | the same, a second run | arm64, a virtual machine on a Mac | the same, a second run |
|---|---|---|---|---|
| processor | AMD EPYC 9V74, 2 given | Intel Xeon 8573C, 2 given | Apple M5, 4 given | Apple M5, 4 given |
| reliefs done | 100 of 100 | 100 of 100 | 100 of 100 | 100 of 100 |
| pages read back and checked under them | 34,162,484, none bad | 28,676,908, none bad | 6,233,756, none bad | 11,661,342, none bad |
| captures, clones, hibernations meanwhile | 184 steps, none failed | 170 steps, none failed | 16 steps, none failed | 21 steps, **1 failed** |
| the same, without reliefs | 203 steps, none failed | 190 steps, none failed | 20 steps, none failed | 39 steps, **1 failed** |
| machines' gate to memory shut, median and most | 1.5 us, 22 us | 2.3 us, 26 us | 2.8 us, 4.2 ms | 2.9 us, 0.7 ms |
| accesses that had to wait for it | none | 2, 0.01 ms at most | 16, 8.6 ms at most | 3, 2.3 ms at most |
| gate to the worker's calls shut, median and most | 0.41 ms, 7.5 ms | 0.55 ms, 3.0 ms | 0.76 ms, 83 ms | 0.55 ms, 7.1 ms |
| memory a relief takes for itself | 0.5 MiB | 0.5 MiB | 0.5 MiB | 0.5 MiB |

Seen from inside the machines, against as long without a relief:

| with reliefs / without | x86-64 | second run | arm64 | second run |
|---|---|---|---|---|
| longest a machine was held up | 106 ms / 91 ms | 164 ms / 178 ms | 1,382 ms / 485 ms | 1,301 ms / 333 ms |
| the same, median of the ten machines | 83 ms / 69 ms | 102 ms / 110 ms | 499 ms / 297 ms | 461 ms / 244 ms |
| holds over 16 ms, for each second of a machine | 0.43 / 0.29 | 0.59 / 0.34 | 10.96 / 10.59 | 4.59 / 2.85 |
| pages a machine checks a second | 45,647 / 49,536 | 36,688 / 39,025 | 6,401 / 8,805 | 13,909 / 21,562 |

A machine here is held up for a tenth of a second and more even with no relief at
all, and is so somewhat more often with reliefs. We have not told apart what the
gates do there from the processor time a relief takes. How long the longest pause
would be on a real server, this does not say. The work lost, 6% and 8% on x86-64,
27% and 35% on the Mac, is with a relief every 0.7 s or so; nobody would do more
than one.

**The Mac's figures are the worse ones, and were taken on a Mac busy with other
work.** Its machines were still slow from their start when the measure began, and
one thing there is not explained: they sometimes all but stop, and do not answer
Virtax for up to a minute. That is the step that failed in the last run, once with
reliefs and once without. It also came in a virtual machine started afresh, where
the relay had never been loaded. The Mac was short of memory then and had
compressed half of the virtual machine's: we suspect that and have not shown it,
and we have too few runs to say that reliefs do not make it likelier. It never
came on x86-64.

Eleven more such measures are in [`results/`](results) with every figure, a fifth of
the relay as it is now and ten of what it was on the way here: 1,500 reliefs in
all, 347 million pages checked under them, none bad. [The workflow](.github/workflows/judge.yml) makes
them again on a fork, for free. The authors' own test suite was run with
reliefs under it all along, 440 and then 428: 105 of its 106 tests passed each
time, and the other fails at times without reliefs as well: [results/official-suite.md](results/official-suite.md).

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
