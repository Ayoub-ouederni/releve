# The measures

Each file is what `./releve judge --machines 10 --swaps 100` wrote: a hundred
reliefs under ten machines, in turns with as long without. Hours are UTC. The last
five, in bold, are of the relay as it is now; the first four of them are those of
the [README](../README.md#results). Not here: runs made while the measure itself
was being written, and those of three commits in between (2b95043, 9fea917,
a14a6e4), where everything held.

| when | where | the relay, by commit | pages checked under reliefs | bad | steps, and failed with / without reliefs | work lost |
|---|---|---|---|---|---|---|
| [2026-12-31 04:50](nested-x86_64-2026-12-31T0450.json) | x86-64, GitHub runner | 53e8e83 | 28,348,132 | 0 | 396, 0 / 0 | 8% |
| [2026-12-31 05:32](nested-aarch64-2026-12-31T0532.json) | arm64, on a Mac | 53e8e83 | 16,456,860 | 0 | 72, 0 / 0 | 2% |
| [2026-12-31 05:37](nested-x86_64-2026-12-31T0537.json) | x86-64, GitHub runner | 53e8e83 | 34,596,460 | 0 | 360, 0 / 0 | 7% |
| [2026-12-31 23:25](nested-x86_64-2026-12-31T2325.json) | x86-64, GitHub runner | ac29364 | 33,728,926 | 0 | 378, 0 / 0 | 8% |
| [2026-12-31 23:59](nested-aarch64-2026-12-31T2359.json) | arm64, on a Mac | 9090506 | 12,388,020 | 0 | 48, 1 / 0 | 20% |
| [2027-01-01 00:08](nested-x86_64-2027-01-01T0008.json) | x86-64, GitHub runner | 9090506 | 27,386,156 | 0 | 387, 0 / 0 | 9% |
| [2027-01-01 00:31](nested-aarch64-2027-01-01T0031.json) | arm64, on a Mac | 30fa381 | 18,038,350 | 0 | 72, 0 / 0 | 10% |
| [2027-01-01 00:35](nested-x86_64-2027-01-01T0035.json) | x86-64, GitHub runner | 30fa381 | 25,795,210 | 0 | 333, 0 / 0 | 11% |
| [2027-01-01 01:04](nested-aarch64-2027-01-01T0104.json) | arm64, on a Mac | 0e13a18 | 10,457,128 | 0 | 54, 0 / 0 | 32% |
| [2027-01-01 01:10](nested-x86_64-2027-01-01T0110.json) | x86-64, GitHub runner | 0e13a18 | 29,314,442 | 0 | 522, 0 / 0 | 7% |
| **[2027-01-01 01:41](nested-aarch64-2027-01-01T0141.json)** | arm64, on a Mac | b8674f1 | 6,233,756 | 0 | 36, 0 / 0 | 27% |
| **[2027-01-01 01:46](nested-x86_64-2027-01-01T0146.json)** | x86-64, GitHub runner | b8674f1 | 34,162,484 | 0 | 387, 0 / 0 | 8% |
| **[2027-01-01 01:54](nested-aarch64-2027-01-01T0154.json)** | arm64, on a Mac | b8674f1 | 11,661,342 | 0 | 60, 1 / 1 | 35% |
| **[2027-01-01 02:00](nested-x86_64-2027-01-01T0200.json)** | x86-64, GitHub runner | b8674f1 | 28,676,908 | 0 | 360, 0 / 0 | 6% |
| **[2027-01-01 02:11](nested-x86_64-2027-01-01T0211.json)** | x86-64, GitHub runner | b8674f1 | 30,450,966 | 0 | 522, 0 / 0 | 4% |

The authors' own test suite, with reliefs under it: [official-suite.md](official-suite.md).
