# Relève

*Relève de la garde: the changing of the guard.*

**Change `virtax_host.ko`, the kernel module that holds every machine's memory,
under running Virtax machines. Nothing is stopped, nothing is paused, and the
module keeps its name.**

```console
$ sudo rmmod virtax_host
rmmod: ERROR: Module virtax_host is in use

$ sudo ./releve swap modules/0.1.30/virtax_host.ko
the relay stands before 0.1.22: 11 files, 21 mappings; 803 tasks looked at, none is in it by another way
0.1.30 is loaded as virtax_host, from modules/0.1.30/virtax_host.ko
10 memories, 10 regions, 11 layers handed over, 10 regions written anew; the machines' gate was shut 24 us
0.1.22 is unloaded, the relay is gone; virtax_host is 0.1.30 (953da16b95fc), 392 ms in all
```

**[Watch it: 2 min 14, on a real server](https://github.com/Ayoub-ouederni/releve/releases/download/v1.0/releve.mp4)**

![Ten running machines, and the module changed under them](docs/live.png)

*Ten machines on a real server, a line each, filmed from
[`judge/live.py`](judge/live.py): blue while their memory was 0.1.22's, orange once
it was 0.1.30's. A bar is what a machine did in a tenth of a second.*

| on a bare-metal server, under 4, 10 and 40 running machines | |
|---|---|
| modules changed | **1,100 of 1,100** |
| page reads checked inside the machines meanwhile | **1.15 billion, none wrong** |
| machines' way to their memory shut | **2 to 3 us**, median; 28 us with ten machines when structures are converted |
| longest a machine was held up, ten machines and nothing else there | **3.1 ms** over a hundred changes, 5.6 ms over as long without any |

## Why

Virtax keeps guest memory in a kernel module of its own. That is what makes a
clone share its parent's memory, and it is also why the module cannot be
replaced while a machine runs: every mapping and every open file points into it.
On a cluster, `virtax-install up` drains the worker first. On one server, it
says no:

> the cluster's only worker has to change and runs machines, which have nowhere to
> move […] first: stop or hibernate its machines

And it changes often: each release from 0.1.24 to 0.1.28, five in three days of
December, had a different source for it. With Relève the module changes in half a
second, and the machines work on.

## What it does

- **The official modules, byte for byte.** They are not patched or rebuilt, and know
  nothing of this. Any of the eight releases can follow any other, forward or back.
- **A live memory.** Pages are faulted in, copied on write, frozen, merged and put away on
  disk while the module changes. Clones still share their layers after, and the pages on disk
  stay there and change owner.
- **Structures are converted.** Between 0.1.22 and 0.1.24 they changed shape. Each region is
  written anew, both ways.
- **A proof before anything is unloaded.** The stack of every task is looked at, as
  livepatch does, until nobody is left in the old code. There is no `stop_machine`.
- **A way back at every step.** The new module is tried for real. If it refuses, the machines
  go back to the one they had, without noticing.
- **It can be killed.** `kill -9` at any moment, then `releve recover`: the relief is ended,
  forward or back.
- **The same name.** `lsmod`, `/sys/module/virtax_host` and `/dev` are as Virtax expects them.

Some words, as they are used here: a **relief** is one such change. The **relay**
is the second module, loaded while it lasts. A **gate** is where the relay can
make callers wait. **Regions**, **layers** and **chains** are virtax_host's own:
what a machine maps, a frozen set of pages clones share, and the layers one
region reads through. **Put away** is virtax's word for pages it moved to a file
on disk to stay under a memory limit.

## Try it

It takes:

- a server that runs Virtax and that you can restart ([one is enough](https://docs.virtax.dev/setup/one-server)),
  on x86-64 or arm64, with one of the releases known here: 0.1.22, 0.1.24 to
  0.1.30. `sudo ./releve status` says which is loaded.
- a kernel that takes unsigned modules (Secure Boot off) and was built with
  `CONFIG_KALLSYMS_ALL`, as Debian's, Ubuntu's and Fedora's are; and its headers.
- `make`, `gcc`, `dpkg-deb` and `sudo`. For the measures, also libc's static
  library, `readelf`, `sudo` without a password, and `vx` set up (`VIRTAX_API`,
  `VIRTAX_API_KEY`).

```sh
make -C carry                 # the relay, for the running kernel
./releve fetch                # the eight official releases of the module, checked and built, in modules/
sudo ./releve status
sudo ./releve swap modules/0.1.30/virtax_host.ko
```

It is refused, with everything as before, when something is not as it must be; and
`sudo ./releve recover` ends one that was cut short.

The module given this way is the one loaded, not the one installed: the server has its
installed one again once it restarts. `sudo ./releve swap` alone gives the machines the
installed one: do that before the next `virtax-install up`, which wants to find the module it
installed.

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
documentation says, then does all of the above. It is for a server you can throw away:
Virtax's installer goes by ssh even to the host it is on, so the script lets this user's
key log in there, and makes one if there is none. With `KEEP=384MiB` before it, Virtax
is set to keep no more than that of its machines' memory, and the rest on disk.

## Results

### On a real server

Bare metal: an Intel Xeon E5-1620 v4, 8 processors, 32 GB; Ubuntu's Linux 7.0, and
Virtax installed as its documentation says, by
[`judge/on_this_server.sh`](judge/on_this_server.sh). Each column is a hundred reliefs,
one after another, between random releases, under machines of 256 MiB that never stop:

|  | 10 machines, nothing else | 10 machines | 10 machines | 40 machines | 40 machines |
|---|---|---|---|---|---|
| reliefs done | 100 of 100, in 56 s | 100 of 100, in 62 s | 100 of 100, in 60 s | 100 of 100, in 83 s | 100 of 100, in 82 s |
| pages read back and checked under them | 38,860,080, none bad | 43,067,392, none bad | 41,444,960, none bad | 222,921,708, none bad | 230,311,446, none bad |
| captures, clones, hibernations meanwhile | none asked for | 194 steps, none failed | 136 steps, none failed | 233 steps, none failed | 162 steps, none failed |
| the same, without reliefs | none asked for | 166 steps, none failed | 125 steps, none failed | 244 steps, none failed | 180 steps, none failed |
| machines' gate to memory shut, structures as they are: median and most | 2.1 us, 3 us | 2.2 us, 14 us | 2.2 us, 22 us | 2.6 us, 4 us | 2.6 us, 8 us |
| the same, structures converted | 28 us, 45 us | 29 us, 40 us | 28 us, 33 us | 126 us, 175 us | 130 us, 246 us |
| accesses that had to wait for it | none | 8, 38 us at most | 2, 18 us at most | 6, 2.3 ms at most | 5, 424 us at most |
| gate to the worker's calls shut, median and most | 0.34 ms, 1.2 ms | 0.34 ms, 1.6 ms | 0.34 ms, 1.5 ms | 0.38 ms, 1.6 ms | 0.37 ms, 1.6 ms |
| memory a relief takes for itself | 0.5 MiB | 0.5 MiB | 0.5 MiB | 1.0 MiB | 1.0 MiB |

Seen from inside the machines, against as long without a relief:

| with reliefs / without | 10 machines, nothing else | 10 machines | 10 machines | 40 machines | 40 machines |
|---|---|---|---|---|---|
| longest a machine was held up | 3.1 ms / 5.6 ms | 9.1 ms / 8.0 ms | 8.1 ms / 6.6 ms | 25.2 ms / 21.3 ms | 19.8 ms / 19.8 ms |
| the same, median of the machines | 2.2 ms / 2.5 ms | 5.3 ms / 5.0 ms | 6.9 ms / 4.3 ms | 12.0 ms / 10.4 ms | 11.3 ms / 9.8 ms |
| pages a machine checks a second | 68,973 / 68,075 | 68,747 / 68,504 | 68,923 / 68,385 | 62,157 / 63,714 | 64,410 / 65,224 |

**A relief does not show in the longest pause**: 3.1 ms over a hundred of them and 5.6 over as
long without, with nothing else on the server. With captures, clones and hibernations beside them
it is 7 to 9 ms either way, and 20 to 25 with forty machines, which leave no processor idle. No
work is lost with ten machines, and 1 to 2% with forty.

Eleven measures were made there; these are the five since our probe keeps its notes in memory
rather than on the machine's disk. All are in [`results/`](results), with every figure.

### With memory on its way to disk and back

The same hundred reliefs with Virtax told to keep 384 MiB of ten machines' memory and to put the
rest away on disk, on a GitHub runner. Here the machines go through the module all along:

| | |
|---|---|
| reliefs done | 100 of 100, each with 189 to 443 MiB of pages on disk |
| page faults of the machines' programs meanwhile | 5.3 million |
| pages read back and checked | 4,750,676, none bad |
| longest a machine was held up, with reliefs / without | 440 ms / 307 ms, on that runner's disk |
| pages a machine checks a second, with / without | 5,539 / 6,105 |

### boxd's own test suite, with the module changed under it

[`tests/official_suite.sh`](tests/official_suite.sh) runs the authors' tests of `virtax_host` while
the module changes under them about once a second. In the latest runs, on GitHub's runners:

| suite | reliefs under it | structures converted | passed |
|---|---|---|---|
| 0.1.30's | 391, between 0.1.27 and 0.1.30 | | **106 of 106** |
| 0.1.22's | 397, between 0.1.22 and 0.1.24 | each time | **92 of 92** |

Those that need a module built with test hooks are left out, by the authors' own list.
[Every run since the first](results/official-suite.md), and what the suite helped us mend.

### On five kernels

[Hops, refusals, kills and traffic](tests/on_debug_kernel.sh) hold on Linux 6.17, 6.18, 7.1 and 7.4,
[as Ubuntu builds them](.github/workflows/kernels.yml) from kernel.org's sources, and on a 7.0 built to
[check every access to memory](.github/workflows/debug-kernel.yml) (KASAN). All the other measures are on
Ubuntu's 7.0.

### Run it again yourself

[The workflow](.github/workflows/judge.yml) makes the same measure on a fork, for free, in ten
minutes or so: turn the workflows on in *Actions*, choose *judge*, *Run workflow*. Virtax's machines are
then virtual machines inside a virtual machine, slower and noisier, and every page is
still right. In all, 3,000 reliefs under running machines
and 1.60 billion pages read back under them, none wrong.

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
   Then faults wait for 2 us or so, while lists, counts and one pointer move.
   Structures of another shape were written beforehand, but for two bitmaps that are
   copied then: 28 us with ten machines.
5. **Probation.** The new module is given its orders again and asked what it
   holds, by its own ABI. If it refuses, everything goes back.
6. **Leave.** Pointers lead straight to the new module, the proof is made again,
   and the old module and the relay are unloaded.

[docs/how-it-works.md](docs/how-it-works.md) has the whole of it, with what
undoes each step, what is refused, and on what it was tried.

It uses Virtax from underneath: its regions, layers, chains and put-away file as
they are in memory, its ABI (`put_away`, `held`) to try the result,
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
| nothing old is used after | [`tests/on_debug_kernel.sh`](tests/on_debug_kernel.sh): hops, refusals, kills, and reliefs under a program whose pages go to disk and back, on a kernel that checks every access (KASAN) |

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
