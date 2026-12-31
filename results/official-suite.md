# The authors' own suite, with reliefs under it

`worker/kernel/tests/memory` of Virtax 0.1.28, on the official module, left alone
or changed between 0.1.27 and 0.1.28 all along ([`tests/official_suite.sh`](../tests/official_suite.sh)).
29 of its 135 tests need a module built with test hooks, and are left out by the
authors' own list. That leaves 106.

| where | reliefs during the suite | passed | failed |
|---|---|---|---|
| x86-64, GitHub runner, Linux 7.0.0-1020-azure | none | 105 | 1 |
| x86-64, GitHub runner, Linux 7.0.0-1020-azure | 358, and 2 refused | 106 | 0 |
| x86-64, GitHub runner, Linux 7.0.0-1020-azure, the next day | none | 106 | 0 |
| x86-64, GitHub runner, Linux 7.0.0-1020-azure, the next day | 388, and 3 refused | 106 | 0 |

- **The one that failed, without a relief**: `giving_up_a_large_layer_mostly_put_away…`
  needs the give-up to last 20 ms to tell anything, and it lasted 12.6. It is a
  matter of timing on that runner, and comes and goes there.
- **The refused** came while a test had the put-away file full on purpose and
  the machines at their limit. That is a refusal by design: see the limits in the
  [README](../README.md#limits).
- The runner is given what two tests ask of a machine: four threads, and a `/dev`
  that is not `noexec`.

## What it found

The suite was worth more than our own tests. With reliefs under it, it failed on
five things that were ours, all mended since:

- a short call waited behind a long one while the calls' gate was closing (now the
  gate closes at a moment without calls);
- machines could go far over the put-away limit while it was lifted (now by 16 MiB,
  64 at the most, and never by more than the file has room for);
- a put-away the worker had just turned off could be turned on again (now the new
  module gets its orders before the worker's calls go on);
- when the put-away file filled up while the limit was lifted, machines stayed
  over it, 13 MiB in that test and 25 in ours, with nowhere to put the rest;
- a machine that wrote faster than the disk was held up after a relief, for more
  than half a second, until all it had been let write was put away. A test takes
  half a second without a page written for a full file: it failed, and left its
  program waiting for ever.

The last two are rare in the suite, so the test that shows them
(`with_the_file_full_a_fault_waits_for_room…`) was run sixty times over on
GitHub's runners: with the relay as it was, it failed in each of its first two
rounds; without reliefs, never. Now nothing leaves for the file while a relief
goes on, and [`tests/slow_disk.sh`](../tests/slow_disk.sh) looks for both.
