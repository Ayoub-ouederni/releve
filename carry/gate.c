// SPDX-License-Identifier: GPL-2.0
#include <linux/delay.h>
#include <linux/ktime.h>
#include <linux/random.h>
#include <linux/init.h>

#include "carry.h"

#define CARRY_CLOSED (1LL << 62)
/* A gate is closed for less than a sleep and a wake take: look this long before sleeping. */
#define CARRY_LOOK_NS 20000

#define CARRY_GATE(gate, called)                                                                                  \
	struct carry_gate gate = {                                                                                \
		.name = called,                                                                                   \
		.word = ATOMIC64_INIT(0),                                                                         \
		.outside = __WAIT_QUEUE_HEAD_INITIALIZER(gate.outside),                                           \
		.emptied = __WAIT_QUEUE_HEAD_INITIALIZER(gate.emptied),                                           \
	}

/* The worker's and the storage server's calls. Closed first: a call may fault. */
CARRY_GATE(carry_calls, "calls");
/* The machines' own touches of their memory. */
CARRY_GATE(carry_faults, "faults");

static unsigned long carry_secret __ro_after_init;

void __init carry_gates_init(void)
{
	carry_secret = get_random_long();
}

unsigned long carry_mark(const void *at)
{
	return carry_secret ^ (unsigned long)at;
}

static bool carry_count_in(struct carry_gate *gate)
{
	s64 word = atomic64_read(&gate->word);

	do {
		if (word & CARRY_CLOSED)
			return false;
	} while (!atomic64_try_cmpxchg_acquire(&gate->word, &word, word + 1));
	return true;
}

/* Goes in without waiting; false when the gate is closed. */
bool carry_enter_now(struct carry_gate *gate, struct carry_visit *visit)
{
	if (!carry_count_in(gate))
		return false;
	WRITE_ONCE(visit->mark, carry_mark(&visit->mark));
	barrier();
	return true;
}

static bool carry_is_open(struct carry_gate *gate)
{
	return !(atomic64_read(&gate->word) & CARRY_CLOSED);
}

/* Waits until the gate opens, outside it and not counted. */
void carry_wait_outside(struct carry_gate *gate)
{
	u64 came = ktime_get_ns();
	u64 waited;
	s64 most;

	while (!carry_is_open(gate) && !need_resched() && ktime_get_ns() - came < CARRY_LOOK_NS)
		cpu_relax();
	wait_event(gate->outside, carry_is_open(gate));
	waited = ktime_get_ns() - came;
	atomic64_inc(&gate->waited);
	most = atomic64_read(&gate->longest_wait);
	while (most < waited && !atomic64_try_cmpxchg_relaxed(&gate->longest_wait, &most, waited))
		;
}

void carry_enter(struct carry_gate *gate, struct carry_visit *visit)
{
	while (!carry_enter_now(gate, visit))
		carry_wait_outside(gate);
}

void carry_leave(struct carry_gate *gate, struct carry_visit *visit)
{
	barrier();
	WRITE_ONCE(visit->mark, 0);
	if (atomic64_dec_return_release(&gate->word) == CARRY_CLOSED)
		wake_up(&gate->emptied);
}

/*
 * Closes the gate at a moment nobody is inside, if there is one within
 * `most_us`. It stays open until then: nobody waits for anybody to leave.
 */
bool carry_close_empty(struct carry_gate *gate, u64 most_us)
{
	u64 until = ktime_get_ns() + most_us * NSEC_PER_USEC;
	s64 nobody;

	do {
		nobody = 0;
		if (atomic64_try_cmpxchg_acquire(&gate->word, &nobody, CARRY_CLOSED)) {
			gate->closed_at = ktime_get_ns();
			return true;
		}
		usleep_range(20, 50);
	} while (ktime_get_ns() < until);
	return false;
}

/*
 * Closes the gate and waits at most `most_us` for whoever is inside to leave.
 * True: it is closed and nobody is inside. False: it is open again, as if it
 * had never closed.
 */
bool carry_close(struct carry_gate *gate, u64 most_us)
{
	u64 began = ktime_get_ns();

	gate->closed_at = began;
	atomic64_or(CARRY_CLOSED, &gate->word);
	while (atomic64_read_acquire(&gate->word) != CARRY_CLOSED && ktime_get_ns() - began < CARRY_LOOK_NS)
		cpu_relax();
	if (wait_event_hrtimeout(gate->emptied, atomic64_read_acquire(&gate->word) == CARRY_CLOSED,
				 us_to_ktime(most_us)) == 0)
		return true;
	if (atomic64_read_acquire(&gate->word) == CARRY_CLOSED)
		return true;
	carry_open(gate);
	return false;
}

/* Opens the gate and answers how long it was closed, in ns. */
u64 carry_open(struct carry_gate *gate)
{
	u64 closed = ktime_get_ns() - gate->closed_at;

	atomic64_andnot(CARRY_CLOSED, &gate->word);
	wake_up_all(&gate->outside);
	return closed;
}
