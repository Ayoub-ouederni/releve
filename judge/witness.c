// SPDX-License-Identifier: GPL-2.0
/*
 * Runs inside each machine and never stops touching its memory. It checks
 * every page it reads back and notes every time it was held up.
 *
 *   still   pages written once, each from a seed and its own number, then
 *           only read: a page lost, swapped for another or gone back in time
 *           no longer adds up.
 *   ring    pages written again for ever, each with the number of the step
 *           that wrote it. What a page must hold follows from the step it is
 *           read at, so a write lost while the module changed is seen.
 *   holds   each time from one step to the next longer than 20 us, less the
 *           sleep asked for, with the clock at its start; and how many of
 *           each length there were, in eighths of a doubling from 1 us on.
 *
 * usage: witness FILE STILL_MIB RING_MIB [SLEEP_US [STEPS]]
 *        witness FILE
 * FILE holds a struct told, always up to date; `releve` reads it. It is to be in
 * memory (/run): on a disk, its own write-back would hold the witness up. Without
 * sizes, says what another one wrote there, every 50 ms, for judge/live.py:
 * the clock, its steps, its bad pages, the longest hold since this began, in ns.
 */
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#define PAGE 4096
#define WORDS (PAGE / 8)
#define HOLDS 32768
#define LENGTHS 256

struct told {
	uint64_t magic, steps, still_laps, still_bad, ring_laps, ring_bad;
	uint64_t first_bad_page, first_bad_step, first_bad_kind;
	uint64_t started, now, holds;
	struct { uint64_t at, took; } hold[HOLDS];
	uint64_t lengths[LENGTHS];
};

static uint64_t clock_ns(clockid_t clock)
{
	struct timespec t;

	clock_gettime(clock, &t);
	return t.tv_sec * 1000000000ull + t.tv_nsec;
}

static int length_of(uint64_t ns)
{
	int doublings = 63 - __builtin_clzll(ns), at = (doublings - 10) * 8 + (ns >> (doublings - 3) & 7);

	return at < LENGTHS ? at : LENGTHS - 1;
}

static uint64_t mix(uint64_t x)
{
	x += 0x9e3779b97f4a7c15ull;
	x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ull;
	x = (x ^ (x >> 27)) * 0x94d049bb133111ebull;
	return x ^ (x >> 31);
}

static void fill(uint64_t *page, uint64_t number)
{
	uint64_t x = mix(number);

	for (int i = 0; i < WORDS; i++)
		page[i] = x + (uint64_t)i * 0xd6e8feb86659fd93ull;
}

/* How many words are not what `number` writes. */
static uint64_t wrong(const uint64_t *page, uint64_t number)
{
	uint64_t x = mix(number), bad = 0;

	for (int i = 0; i < WORDS; i++)
		bad += page[i] != x + (uint64_t)i * 0xd6e8feb86659fd93ull;
	return bad;
}

static int follow(const char *file)
{
	int fd = open(file, O_RDONLY);
	const struct told *told = mmap(0, sizeof(*told), PROT_READ, MAP_SHARED, fd, 0);
	uint64_t seen, longest = 0;

	if (fd < 0 || told == MAP_FAILED)
		return 1;
	for (seen = told->holds;; usleep(50000)) {
		uint64_t holds = __atomic_load_n(&told->holds, __ATOMIC_ACQUIRE);

		for (; seen < holds; seen++)
			if (told->hold[seen % HOLDS].took > longest)
				longest = told->hold[seen % HOLDS].took;
		if (printf("%llu %llu %llu %llu\n", (unsigned long long)clock_ns(CLOCK_MONOTONIC), (unsigned long long)told->steps,
			   (unsigned long long)(told->still_bad + told->ring_bad), (unsigned long long)longest) < 0 || fflush(stdout))
			return 0;
	}
}

int main(int argc, char **argv)
{
	if (argc == 2)
		return follow(argv[1]);

	uint64_t still_pages = strtoull(argv[2], 0, 0) * 256, ring_pages = strtoull(argv[3], 0, 0) * 256;
	uint64_t sleep_ns = (argc > 4 ? strtoull(argv[4], 0, 0) : 1000) * 1000;
	uint64_t steps = argc > 5 ? strtoull(argv[5], 0, 0) : 100;
	uint64_t seed = clock_ns(CLOCK_MONOTONIC) << 20, step, last;
	int fd = open(argv[1], O_RDWR | O_CREAT | O_TRUNC, 0644);
	uint64_t *still, *ring;
	struct told *told;

	if (fd < 0 || ftruncate(fd, sizeof(*told)))
		return 1;
	told = mmap(0, sizeof(*told), PROT_READ | PROT_WRITE, MAP_SHARED | MAP_POPULATE, fd, 0);
	still = mmap(0, still_pages * PAGE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	ring = mmap(0, ring_pages * PAGE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	if (told == MAP_FAILED || still == MAP_FAILED || ring == MAP_FAILED)
		return 1;
	for (uint64_t i = 0; i < still_pages; i++)
		fill(still + i * WORDS, seed + i);
	for (uint64_t i = 0; i < ring_pages; i++)
		fill(ring + i * WORDS, ~seed + i);
	told->started = clock_ns(CLOCK_REALTIME);
	told->magic = 0x73736e74697721ull;
	last = clock_ns(CLOCK_MONOTONIC);
	for (step = ring_pages;; step++) {
		uint64_t s = step % still_pages, r = step % ring_pages, now, bad;

		bad = wrong(still + s * WORDS, seed + s);
		if (bad) {
			if (!told->still_bad++ && !told->ring_bad)
				told->first_bad_page = s, told->first_bad_step = step, told->first_bad_kind = 1;
			fill(still + s * WORDS, seed + s);
		}
		bad = wrong(ring + r * WORDS, ~seed + step - ring_pages);
		if (bad && !told->ring_bad++ && !told->still_bad)
			told->first_bad_page = r, told->first_bad_step = step, told->first_bad_kind = 2;
		fill(ring + r * WORDS, ~seed + step);
		told->steps = step;
		told->still_laps = step / still_pages;
		told->ring_laps = step / ring_pages;
		now = clock_ns(CLOCK_MONOTONIC);
		if (now - last > 20000) {
			uint64_t n = told->holds % HOLDS;

			told->hold[n].at = clock_ns(CLOCK_REALTIME) - (now - last);
			told->hold[n].took = now - last;
			told->lengths[length_of(now - last)]++;
			__atomic_store_n(&told->holds, told->holds + 1, __ATOMIC_RELEASE);
		}
		last = now;
		if (step % steps == 0) {
			struct timespec until;

			told->now = clock_ns(CLOCK_REALTIME);
			last = now + sleep_ns;
			until.tv_sec = last / 1000000000ull;
			until.tv_nsec = last % 1000000000ull;
			clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &until, 0);
			/* Waking late is being held up; waking at all takes some, told apart by its size. */
			if (clock_ns(CLOCK_MONOTONIC) < last)
				last = clock_ns(CLOCK_MONOTONIC);
		}
	}
}
