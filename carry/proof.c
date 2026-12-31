// SPDX-License-Identifier: GPL-2.0
/*
 * The proof that no task is in a module's code, made while everything runs.
 *
 * Once no hook leads into the module, a task can only be in it from before.
 * Each task is then looked at until it is seen, once, with no return address
 * into the module on its stack: from there it can never be back. No task is
 * stopped for it. One that sleeps or waits for a CPU is read as it is, and
 * the reading counts only when the task has not run meanwhile; one that runs
 * is looked at by an interrupt on its own CPU, and when that does not see
 * where it was, by a thread that takes its place there for a moment.
 *
 * What a stack does not show is a task that has read a hook and has not yet
 * called it. synchronize_rcu_tasks() waits, first, for every task to have
 * slept of its own will or been outside the kernel.
 */
#include <linux/delay.h>
#include <linux/ktime.h>
#include <linux/rcupdate.h>
#include <linux/sched/signal.h>
#include <linux/sched/task.h>
#include <linux/sched/task_stack.h>
#include <linux/kallsyms.h>
#include <linux/rethook.h>
#include <linux/sizes.h>
#include <linux/smp.h>
#include <linux/stacktrace.h>
#include <asm/irq_regs.h>
#ifdef CONFIG_X86
#include <asm/unwind.h>
#endif

#include "carry.h"

enum carry_seen { CARRY_OUTSIDE, CARRY_INSIDE, CARRY_RAN };

struct carry_look {
	struct task_struct *task;
	const struct module *target;
	bool through_gates;
	enum carry_seen seen;
};

static bool carry_code(const struct carry_look *look, unsigned long word)
{
#ifdef CONFIG_ARM64_PTR_AUTH_KERNEL
	/* Return addresses are signed there, in the bits an address leaves free. */
	word = (unsigned long)ptrauth_strip_kernel_insn_pac(word);
#endif
	return within_module_mem_type(word, look->target, MOD_TEXT);
}

/*
 * Reads the stack from its outer end in. A visit's mark, when visits count
 * as outside, ends it: all that is deeper was called through the gate, which
 * counts it. Any word that could be a return address into the module says
 * inside, though it may be a leftover.
 */
static noinline __no_sanitize_address enum carry_seen carry_words(const struct carry_look *look, unsigned long from,
								  unsigned long to, bool *visits)
{
	unsigned long at;

	*visits = false;
	for (at = to - sizeof(at); at >= from; at -= sizeof(at)) {
		unsigned long word = READ_ONCE_NOCHECK(*(unsigned long *)at);

		if (look->through_gates && word == carry_mark((void *)at)) {
			*visits = true;
			return CARRY_OUTSIDE;
		}
		if (carry_code(look, word))
			return CARRY_INSIDE;
	}
	return CARRY_OUTSIDE;
}

/*
 * The kernel's tracers (function_graph, fprobes, kretprobes) take a return
 * address off the stack, to be there when the function returns, and keep it
 * elsewhere until then. True when one they keep for this task leads into the
 * module: its stack alone would not say so.
 */
static bool carry_put_aside(const struct carry_look *look)
{
#ifdef CONFIG_FUNCTION_GRAPH_TRACER
	{
		const unsigned long *aside = READ_ONCE(look->task->ret_stack);
		int count = min_t(int, READ_ONCE(look->task->curr_ret_stack), SZ_4K / sizeof(*aside)), at;

		for (at = 0; aside && at < count; at++)
			if (carry_code(look, READ_ONCE(aside[at])))
				return true;
	}
#endif
#ifdef CONFIG_RETHOOK
	{
		const struct llist_node *node = READ_ONCE(look->task->rethooks.first);
		int at;

		for (at = 0; node && at < 4096; at++, node = READ_ONCE(node->next))
			if (carry_code(look, READ_ONCE(llist_entry(node, struct rethook_node, llist)->ret_addr)))
				return true;
	}
#endif
	return false;
}

/* One proof at a time (carry.c's lock), one look at a time in it, and too much for a stack. */
static unsigned long carry_calls_seen[96];

/*
 * What the kernel's unwinder makes of a stack, once all of it is known: from
 * its outer end in, as carry_words() reads it.
 */
static enum carry_seen carry_judge(const struct carry_look *look, int count)
{
	int at;

	for (at = count - 1; at >= 0; at--) {
		if (carry_code(look, carry_calls_seen[at]))
			return CARRY_INSIDE;
		if (look->through_gates && within_module_mem_type(carry_calls_seen[at], THIS_MODULE, MOD_TEXT))
			return CARRY_OUTSIDE;
	}
	return CARRY_OUTSIDE;
}

#ifdef CONFIG_X86
/*
 * A word into the module on a stack: a call the task is in, or a leftover in
 * a part of a frame never written. The unwinder tells them apart, through
 * interrupts too, and says when it lost its way: then it is not believed.
 */
static enum carry_seen carry_unwound(const struct carry_look *look, struct unwind_state *state)
{
	int count = 0;

	for (; !unwind_done(state); unwind_next_frame(state)) {
		struct pt_regs *registers = unwind_get_entry_regs(state, NULL);
		unsigned long call;

		if (registers && user_mode(registers))
			return carry_judge(look, count);
		call = unwind_get_return_address(state);
		if (!call || count == ARRAY_SIZE(carry_calls_seen))
			return CARRY_INSIDE;
		carry_calls_seen[count++] = call;
	}
	return unwind_error(state) ? CARRY_INSIDE : carry_judge(look, count);
}
#endif

/*
 * The registers this interrupt found, when it broke into what the task was
 * doing on its own stack. arm64 keeps them for whoever asks. x86 does so for
 * its timer alone: there they are found on the way back out of the interrupt,
 * and `state` is left at them.
 */
#ifdef CONFIG_X86
static struct pt_regs *carry_broken_into(struct unwind_state *state)
{
	unsigned long page = (unsigned long)task_stack_page(current);

	for (unwind_start(state, current, NULL, NULL); !unwind_done(state); unwind_next_frame(state)) {
		struct pt_regs *registers = unwind_get_entry_regs(state, NULL);

		if (registers && (user_mode(registers) || kernel_stack_pointer(registers) - page < THREAD_SIZE))
			return registers;
	}
	return NULL;
}
#endif

static void carry_look_here(void *data)
{
	struct carry_look *look = data;
	struct pt_regs *registers;
	unsigned long stack, top;
	bool visits;
#ifdef CONFIG_X86
	struct unwind_state state;

	registers = carry_broken_into(&state);
#else
	registers = get_irq_regs();
#endif

	look->seen = CARRY_RAN;
	if (current != look->task || !registers || carry_gets_wrong(blind))
		return;
	if (user_mode(registers)) {
		look->seen = CARRY_OUTSIDE;
		return;
	}
	top = (unsigned long)task_stack_page(current) + THREAD_SIZE;
	stack = ALIGN_DOWN(kernel_stack_pointer(registers), sizeof(long));
	if (stack >= top || stack < top - THREAD_SIZE)
		return;
	look->seen = carry_words(look, stack, top, &visits);
	if (look->seen == CARRY_OUTSIDE && visits)
		return;
	if (carry_code(look, instruction_pointer(registers)) || carry_put_aside(look))
		look->seen = CARRY_INSIDE;
#ifdef CONFIG_ARM64
	if (carry_code(look, registers->regs[30]))
		look->seen = CARRY_INSIDE;
#endif
#ifdef CONFIG_X86
	if (look->seen == CARRY_INSIDE)
		look->seen = carry_unwound(look, &state);
#endif
}

static unsigned long carry_saved_stack(const struct task_struct *task)
{
#ifdef CONFIG_ARM64
	return READ_ONCE(task->thread.cpu_context.sp);
#else
	return READ_ONCE(task->thread.sp);
#endif
}

#ifndef CONFIG_X86
/*
 * The same for a sleeping task on arm64. The unwinder is believed there only
 * for one that went to sleep by calls alone: across an exception it may miss
 * a call, and does not say so.
 */
static enum carry_seen carry_unwound(const struct carry_look *look)
{
	static char name[KSYM_SYMBOL_LEN];
	int count = stack_trace_save_tsk(look->task, carry_calls_seen, ARRAY_SIZE(carry_calls_seen), 0);
	int at;

	if (count < 3 || count >= ARRAY_SIZE(carry_calls_seen))
		return CARRY_INSIDE;
	for (at = count - 1; at >= 0; at--) {
		if (look->through_gates && within_module_mem_type(carry_calls_seen[at], THIS_MODULE, MOD_TEXT))
			break;
		sprint_symbol_no_offset(name, carry_calls_seen[at]);
		if (!strncmp(name, "el1", 3))
			return CARRY_INSIDE;
	}
	return carry_judge(look, count);
}
#endif

/*
 * Whether the task sleeps, and all it does in the module is wait in
 * `function`: it is in none of what `function` calls.
 */
bool carry_sleeps_in(struct task_struct *task, struct module *module, unsigned long function)
{
	struct carry_look look = { .task = task, .target = module };
	unsigned long size = 0, before;
	struct mod_kallsyms *table;
	unsigned long *calls = carry_calls_seen;
	bool found = false;
	int count, at;

	rcu_read_lock();
	table = rcu_dereference(module->kallsyms);
	for (at = 1; table && at < table->num_symtab; at++)
		if (table->symtab[at].st_value == function && table->symtab[at].st_size)
			size = table->symtab[at].st_size;
	rcu_read_unlock();
	before = READ_ONCE(task->nvcsw) + READ_ONCE(task->nivcsw);
	smp_rmb();
	if (!size || READ_ONCE(task->on_cpu) || (READ_ONCE(task->on_rq) && !READ_ONCE(task->se.sched_delayed)))
		return false;
	count = stack_trace_save_tsk(task, calls, ARRAY_SIZE(carry_calls_seen), 0);
	for (at = 0; at < count; at++) {
		if (!carry_code(&look, calls[at]))
			continue;
		if (calls[at] - function >= size)
			return false;
		found = true;
	}
	smp_rmb();
	return found && !READ_ONCE(task->on_cpu) && READ_ONCE(task->nvcsw) + READ_ONCE(task->nivcsw) == before;
}

static unsigned long carry_switches(const struct task_struct *task)
{
	return READ_ONCE(task->nvcsw) + READ_ONCE(task->nivcsw);
}

/* The caller is in an RCU read section: a stack is freed only after one. */
static enum carry_seen carry_look(struct carry_look *look)
{
	struct task_struct *task = look->task;
	unsigned long before, stack, top;
	enum carry_seen seen;
	bool visits;
	void *page;

	if (READ_ONCE(task->exit_state))
		return CARRY_OUTSIDE;
	if (READ_ONCE(task->on_cpu)) {
		if (smp_call_function_single(task_cpu(task), carry_look_here, look, 1))
			return CARRY_RAN;
		return look->seen;
	}
	before = carry_switches(task);
	smp_rmb();
	if (READ_ONCE(task->on_cpu))
		return CARRY_RAN;
	page = READ_ONCE(task->stack);
	if (!page)
		return CARRY_OUTSIDE;
	top = (unsigned long)page + THREAD_SIZE;
	stack = carry_saved_stack(task);
	if (stack >= top || stack < (unsigned long)page || !IS_ALIGNED(stack, sizeof(long)))
		return CARRY_RAN;
	seen = carry_words(look, stack, top, &visits);
	if (seen == CARRY_OUTSIDE && !visits && carry_put_aside(look))
		seen = CARRY_INSIDE;
#ifdef CONFIG_X86
	if (seen == CARRY_INSIDE) {
		struct unwind_state state;

		unwind_start(&state, task, NULL, NULL);
		seen = carry_unwound(look, &state);
	}
#else
	if (seen == CARRY_INSIDE && (!READ_ONCE(task->on_rq) || READ_ONCE(task->se.sched_delayed)))
		seen = carry_unwound(look);
#endif
	smp_rmb();
	if (READ_ONCE(task->on_cpu) || carry_switches(task) != before)
		return CARRY_RAN;
	return seen;
}

/* In a thread of the kernel's own on the CPU the task was on: it is off it as long as this runs. */
static int carry_look_beside(void *data)
{
	struct carry_look *look = data;

	rcu_read_lock();
	look->seen = carry_look(look);
	rcu_read_unlock();
	return 0;
}

/* An interrupt has had this long to see where a task that keeps running is. */
#define CARRY_BESIDE_NS (20 * NSEC_PER_MSEC)

/*
 * Looks at every task until none is left that could be in the module's code,
 * but for `besides`. With `through_gates`, a task that went in by a gate
 * counts as outside: the gate counts it. -EBUSY after `most_ms`, with the
 * name of one that is still inside.
 */
int carry_prove_empty(struct module *target, bool through_gates, const struct task_struct *besides, u32 most_ms,
		      struct carry_proof *proof)
{
	struct carry_look look = { .target = target, .through_gates = through_gates };
	struct task_struct *process, *task, **suspects;
	u64 began = ktime_get_ns(), looked;
	u32 room = 1024, count = 0, at;
	int error = 0;

	memset(proof, 0, sizeof(*proof));
	synchronize_rcu_tasks();
	looked = ktime_get_ns();
	proof->grace_us = (looked - began) / NSEC_PER_USEC;

	rcu_read_lock();
	for_each_process_thread(process, task)
		room++;
	rcu_read_unlock();
	suspects = kvmalloc_array(room, sizeof(*suspects), GFP_KERNEL);
	if (!suspects)
		return -ENOMEM;

	/* A task born later is born outside: nothing in virtax_host makes one. */
	rcu_read_lock();
	for_each_process_thread(process, task) {
		proof->tasks++;
		if (task == current || task == besides)
			continue;
		look.task = task;
		if (carry_look(&look) == CARRY_OUTSIDE)
			continue;
		if (count == room) {
			error = -EAGAIN;
			break;
		}
		suspects[count++] = get_task_struct(task);
	}
	rcu_read_unlock();
	proof->suspects = count;

	while (count && !error) {
		for (at = 0; at < count;) {
			enum carry_seen seen;

			look.task = suspects[at];
			rcu_read_lock();
			seen = carry_look(&look);
			rcu_read_unlock();
			proof->looks++;
			if (seen == CARRY_RAN && ktime_get_ns() - looked > CARRY_BESIDE_NS &&
			    !smp_call_on_cpu(task_cpu(look.task), carry_look_beside, &look, false)) {
				seen = look.seen;
				proof->beside++;
			}
			if (seen != CARRY_OUTSIDE) {
				at++;
				continue;
			}
			put_task_struct(suspects[at]);
			suspects[at] = suspects[--count];
		}
		if (count && ktime_get_ns() - looked > (u64)most_ms * NSEC_PER_MSEC)
			error = -EBUSY;
		else if (count)
			usleep_range(100, 200);
	}
	proof->left = count;
	if (count)
		get_task_comm(proof->who, suspects[0]);
	for (at = 0; at < count; at++)
		put_task_struct(suspects[at]);
	kvfree(suspects);
	proof->look_us = (ktime_get_ns() - looked) / NSEC_PER_USEC;
	return error;
}
