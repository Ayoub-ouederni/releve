# The measures

Each file is what `./releve judge` wrote: a hundred reliefs under running
machines, in turns with as long without. Hours are UTC. In bold, those of the relay
as it is now: no commit since b8674f1 has changed it, but for the releases it knows.
The [README](../README.md#results) says what they come to. Not here: runs made
while the measure itself was being written, and those of three commits in between
(2b95043, 9fea917, a14a6e4), where everything held.
Up to 10:07 on 1 January the witness in each machine kept its notes on the machine's
disk, and since then in memory: the two longest holds on bare metal are from before.

| when | where | machines | the relay, by commit | pages checked under reliefs | bad | steps, and failed with / without reliefs | longest hold, ms, with / without | work lost |
|---|---|---|---|---|---|---|---|---|
| [2026-12-31 04:50](nested-x86_64-2026-12-31T0450.json) | x86-64, GitHub runner | 10 | 53e8e83 | 28,348,132 | 0 | 396, 0 / 0 | 211 / 166 | 8% |
| [2026-12-31 05:32](nested-aarch64-2026-12-31T0532.json) | arm64, on a Mac | 10 | 53e8e83 | 16,456,860 | 0 | 72, 0 / 0 | 576 / 576 | 2% |
| [2026-12-31 05:37](nested-x86_64-2026-12-31T0537.json) | x86-64, GitHub runner | 10 | 53e8e83 | 34,596,460 | 0 | 360, 0 / 0 | 120 / 95 | 7% |
| [2026-12-31 23:25](nested-x86_64-2026-12-31T2325.json) | x86-64, GitHub runner | 10 | ac29364 | 33,728,926 | 0 | 378, 0 / 0 | 136 / 96 | 8% |
| [2026-12-31 23:59](nested-aarch64-2026-12-31T2359.json) | arm64, on a Mac | 10 | 9090506 | 12,388,020 | 0 | 48, 1 / 0 | 1596 / 1540 | 20% |
| [2027-01-01 00:08](nested-x86_64-2027-01-01T0008.json) | x86-64, GitHub runner | 10 | 9090506 | 27,386,156 | 0 | 387, 0 / 0 | 233 / 194 | 9% |
| [2027-01-01 00:31](nested-aarch64-2027-01-01T0031.json) | arm64, on a Mac | 10 | 30fa381 | 18,038,350 | 0 | 72, 0 / 0 | 477 / 979 | 10% |
| [2027-01-01 00:35](nested-x86_64-2027-01-01T0035.json) | x86-64, GitHub runner | 10 | 30fa381 | 25,795,210 | 0 | 333, 0 / 0 | 355 / 168 | 11% |
| [2027-01-01 01:04](nested-aarch64-2027-01-01T0104.json) | arm64, on a Mac | 10 | 0e13a18 | 10,457,128 | 0 | 54, 0 / 0 | 585 / 451 | 32% |
| [2027-01-01 01:10](nested-x86_64-2027-01-01T0110.json) | x86-64, GitHub runner | 10 | 0e13a18 | 29,314,442 | 0 | 522, 0 / 0 | 200 / 145 | 7% |
| **[2027-01-01 01:41](nested-aarch64-2027-01-01T0141.json)** | arm64, on a Mac | 10 | b8674f1 | 6,233,756 | 0 | 36, 0 / 0 | 1382 / 485 | 27% |
| **[2027-01-01 01:46](nested-x86_64-2027-01-01T0146.json)** | x86-64, GitHub runner | 10 | b8674f1 | 34,162,484 | 0 | 387, 0 / 0 | 106 / 91 | 8% |
| **[2027-01-01 01:54](nested-aarch64-2027-01-01T0154.json)** | arm64, on a Mac | 10 | b8674f1 | 11,661,342 | 0 | 60, 1 / 1 | 1301 / 333 | 35% |
| **[2027-01-01 02:00](nested-x86_64-2027-01-01T0200.json)** | x86-64, GitHub runner | 10 | b8674f1 | 28,676,908 | 0 | 360, 0 / 0 | 164 / 178 | 6% |
| **[2027-01-01 02:11](nested-x86_64-2027-01-01T0211.json)** | x86-64, GitHub runner | 10 | b8674f1 | 30,450,966 | 0 | 522, 0 / 0 | 121 / 120 | 4% |
| **[2027-01-01 09:40](metal-x86_64-2027-01-01T0940.json)** | **x86-64, bare metal** | 10 | b8674f1 | 43,776,530 | 0 | 333, 0 / 0 | 7 / 7 | none |
| **[2027-01-01 09:44](metal-x86_64-2027-01-01T0944.json)** | **x86-64, bare metal** | 10 | b8674f1 | 43,791,600 | 0 | 333, 0 / 0 | 10 / 8 | none |
| **[2027-01-01 09:48](metal-x86_64-2027-01-01T0948.json)** | **x86-64, bare metal** | 4 | b8674f1 | 16,122,640 | 0 | 324, 0 / 0 | 5 / 4 | none |
| **[2027-01-01 09:51](metal-x86_64-2027-01-01T0951.json)** | **x86-64, bare metal** | 4 | b8674f1 | 14,714,400 | 0 | 99, 0 / 0 | 4 / 4 | none |
| **[2027-01-01 09:54](metal-x86_64-2027-01-01T0954.json)** | **x86-64, bare metal** | 40 | b8674f1 | 226,096,990 | 0 | 387, 0 / 0 | 129 / 18 | 2% |
| **[2027-01-01 10:02](nested-x86_64-2027-01-01T1002.json)** | x86-64, GitHub runner | 10 | b8674f1 | 28,375,184 | 0 | 351, 0 / 0 | 168 / 144 | 7% |
| **[2027-01-01 10:07](metal-x86_64-2027-01-01T1007.json)** | **x86-64, bare metal** | 40 | b8674f1 | 226,959,076 | 0 | 459, 0 / 0 | 542 / 18 | 2% |
| **[2027-01-01 10:12](metal-x86_64-2027-01-01T1012.json)** | **x86-64, bare metal** | 10 | b8674f1 | 43,067,392 | 0 | 360, 0 / 0 | 9 / 8 | none |
| **[2027-01-01 10:15](metal-x86_64-2027-01-01T1015.json)** | **x86-64, bare metal** | 10 | b8674f1 | 38,860,080 | 0 | 0, 0 / 0 | 3 / 6 | none |
| **[2027-01-01 10:19](metal-x86_64-2027-01-01T1019.json)** | **x86-64, bare metal** | 40 | b8674f1 | 222,921,708 | 0 | 477, 0 / 0 | 25 / 21 | 2% |
| **[2027-01-01 10:20](nested-x86_64-2027-01-01T1020.json)** | x86-64, GitHub runner | 10 | b8674f1 | 35,807,376 | 0 | 450, 0 / 0 | 169 / 69 | 7% |
| **[2027-01-01 10:23](metal-x86_64-2027-01-01T1023.json)** | **x86-64, bare metal** | 40 | b8674f1 | 230,311,446 | 0 | 342, 0 / 0 | 20 / 20 | 1% |
| **[2027-01-01 10:27](metal-x86_64-2027-01-01T1027.json)** | **x86-64, bare metal** | 10 | b8674f1 | 41,444,960 | 0 | 261, 0 / 0 | 8 / 7 | none |
| **[2027-01-01 14:41](nested-x86_64-2027-01-01T1441.json)** | x86-64, GitHub runner | 10 | b8674f1 | 33,408,460 | 0 | 396, 0 / 0 | 101 / 77 | 8% |
| **[2027-01-01 14:42](nested-x86_64-2027-01-01T1442.json)** | x86-64, GitHub runner, 384 MiB in memory and the rest on disk | 10 | b8674f1 | 4,750,676 | 0 | 63, 0 / 0 | 440 / 307 | 9% |

The authors' own test suite, with reliefs under it: [official-suite.md](official-suite.md).

## Notes

**What these machines do.** Each has 256 MiB, and its witness goes over the same 96 again and
again. Most of what it touches is mapped already, and such a touch never comes to the module,
relief or not: in the 1,100 reliefs on the real server, 42 touches met the shut gate. So the
tables of the real server tell how little a relief takes from a machine at work in its own memory. Where touches do go
to the module all along is [`tests/limit.py`](../tests/limit.py), and the measure of 14:42, where Virtax
keeps 384 MiB of ten machines' memory and puts the rest on disk: 5.3 million page faults under its
hundred reliefs, 1,298 of which waited at the gate, 39 ms at the most.

**The shorter holds.** On the real server, holds over a millisecond come 1.1 to 1.6 times a
second with reliefs and ten machines, rather than 0.8 to 1.1. With forty, holds over 4 ms are
half as many again.

**10:23.** The longest hold is the same with reliefs and without, 19.8 ms: it is one hold, across the end
of a spell, and counts in both. The next ones are 18.7 and 18.4 ms.

**Two long holds on the real server.** In the first two measures with forty machines, one machine
was held up once, for 129 ms and for 542. No relief was under way during the one of 542, and a
machine was being hibernated; of the other we did not note it. The witness then wrote its notes to a
file on the machine's disk. Since it keeps them in memory, no hold has reached 26 ms in five
measures, two of them with forty machines. So we think that the disk held up the witness.

**GitHub's runners.** The machines are virtual machines inside a virtual machine. The measure of
10:20 also told what went on during each long hold. All those over 56 ms, with reliefs and
without, were of a machine that was being captured just then.

**The Mac.** Its figures are the worse ones, and were taken on a Mac busy with other work. One
thing there is not explained: its machines sometimes all but stop, and do not answer Virtax for
up to a minute. That is the step that failed, once with reliefs and once without. It also came in
a virtual machine started afresh, where the relay had never been loaded. The Mac was short of
memory then and had compressed half of the virtual machine's: we suspect that and have not shown
it, and we have too few runs to say that reliefs do not make it likelier. It never came on
x86-64, on GitHub's runners or on the real server.
