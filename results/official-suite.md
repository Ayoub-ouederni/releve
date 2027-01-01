# The authors' own suite, with reliefs under it

`worker/kernel/tests/memory` of Virtax, on the official module, left alone or
changed between two releases all along: 0.1.27 and 0.1.28, with 0.1.28's suite, and
further down 0.1.27 and 0.1.30, with 0.1.30's ([`tests/official_suite.sh`](../tests/official_suite.sh)).
29 of its 135 tests need a module built with test hooks, and are left out by the
authors' own list. That leaves 106. On GitHub's x86-64 runners, Linux
7.0.0-1020-azure, each time once without reliefs and once with:

| the relay, by commit | passed without | reliefs done | refused | passed with them |
|---|---|---|---|---|
| f146630 | 100 | 493 | 3 | 97 |
| c444e38 | 105 | 484 | 0 | 103 |
| 53e8e83 | 105 | 358 | 2 | 106 |
| 9fea917 | 106 | | | hung in one test: see below |
| ac29364 | 106 | 388 | 3 | 106 |
| a14a6e4 | 106 | 381 | 4 | 106 |
| 9090506 | 106 | 424 | 3 | 106 |
| 30fa381 | 106 | 390 | 20 | 106 |
| 0e13a18 | 105 | 424 | 20 | 106 |
| b8674f1 | 106 | 440 | 2 | 105 |
| the same, again | 106 | 428 | 1 | 105 |
| **the same, with 0.1.30** | 106 | 427 | 0 | 106 |
| **the same, with 0.1.30, again** | 106 | 430 | 0 | 105 |
| **the same, with 0.1.30, a third time** | 106 | 391 | 0 | 106 |
| **the same, with 0.1.22's suite, between 0.1.22 and 0.1.24** | 92 | 397 | 1 | 92 |
| the same, on the real server | no run that counts | 343 | 3 | 103: see below |

- **The first two rows** are from before the first three repairs below, and the
  first from before the runner had what two tests ask of a machine: four threads,
  and a `/dev` that is not `noexec`.
- **0.1.22's suite** has 108 tests, 16 of which need the hooks. Between 0.1.22 and 0.1.24 every
  region is written anew at each relief: 516 of them in that run, under the authors' tests. In 297
  of the 397 reliefs there were pages put away on disk.
- **The one that still fails at times, with reliefs and without**, is always the same:
  `giving_up_a_large_layer_mostly_put_away…` needs the give-up to last 20 ms to
  tell anything, and it lasted 10.6, 12.6, 15.9, 16.7 and 17.2. It is a matter of timing on
  those runners.
- **The refused** came while a test had the put-away file full on purpose and
  the machines at their limit. That is a refusal by design: see
  [how it works](../docs/how-it-works.md#what-is-refused-and-what-it-looks-like). The two runs with twenty were a fault of ours:
  the last in the list below.

## On the real server

It was run there once, on the server of the [README](../README.md#on-a-real-server), with
reliefs between 0.1.27 and 0.1.30. 103 passed, and three did not:

- `a_keep_under_two_pages_is_refused…` asks for what 0.1.27 does not do and 0.1.28
  does (upstream #3071), and by its answer 0.1.27 was in place just then. Our choice of
  a pair.
- `nothing_is_left_once_everything_is_removed` wants the host's free memory back within
  256 MiB, and misses 1,167. It missed 424 without reliefs, in the run that does not
  count. The module held nothing any more: the test looks at that first. Virtax's own
  services were running beside it, which we think is why. We see no leak of
  the relay's: in four runs on GitHub with reliefs nothing is missing there, and on this
  server what the kernel used did not grow with them (1,023 MiB after the first hundred,
  996 after the sixth).
- `giving_up_a_large_layer_mostly_put_away_holds_up_no_other_machines_work…` is the
  one that counts. A short call waited 80 ms while 512 MiB were given up in 197, and
  the test wants less than a third. **That is most likely ours.** In that run, calls waited
  over 50 ms at the relay's gate in 12 of the 343 reliefs, 132 ms at the most. We did
  not match that very call with its relief.
  [How it works](../docs/how-it-works.md#what-is-refused-and-what-it-looks-like) says why.

The run without reliefs there does not count: we started it with 0.1.22 loaded, for
which that suite was not written. The server was given back before we could do it again.

## What it found

The suite was worth more than our own tests. With reliefs under it, it showed
six things that were ours, all mended since:

- a short call waited behind a long one while the calls' gate was closing (now the
  gate closes at a moment without calls);
- machines could go far over the put-away limit while it was lifted (now by 16 MiB,
  64 at the most, and never by more than the file has room for);
- a put-away the worker had just turned off could be turned on again (now the new
  module gets its orders before the worker's calls go on);
- when the put-away file filled up while the limit was lifted, machines stayed
  over it, 13 MiB in that test and 25 in ours, with nowhere to put the rest;
- a machine that wrote faster than the disk was held up after a relief, for one to
  four seconds on a slow disk, until all it had been let write was put away. A
  test takes half a second without a page written for a full file: it failed, and
  left its program waiting for ever;
- machines told to hold far less than they did were kept from putting it away, a
  little at each try, and the relief was refused in the end.

The fourth and fifth are rare in the suite, so the test that shows them
(`with_the_file_full_a_fault_waits_for_room…`) was run over and over, 120 times on
two runners, after each change made there. With the relay of 9fea917 it failed in
each of its first two rounds. A first repair passed 120 rounds of 120, and was
not enough: the next, 9090506, failed in the first round of one runner, when the
disk was too slow for the first try at a hand-over. As it is now: 120 rounds, none failed,
with three such tries among them. Without reliefs it never failed.
[`tests/limit.py`](../tests/limit.py) and [`tests/slow_disk.sh`](../tests/slow_disk.sh)
look for all but the first of these in a few minutes. For the last three, they
were seen to fail with relays that had them.
