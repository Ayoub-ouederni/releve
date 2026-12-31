/* SPDX-License-Identifier: GPL-2.0 */
/*
 * virtax_carry: a module that stands, for the time of a relief, between the
 * running machines and virtax_host. Every way the kernel has into
 * virtax_host (its files' operations, its mappings' operations, its three
 * devices) is led through this module's gates, so that the module behind
 * them can be changed while the machines run.
 */
#ifndef VIRTAX_CARRY_H
#define VIRTAX_CARRY_H

#include <linux/atomic.h>
#include <linux/fs.h>
#include <linux/miscdevice.h>
#include <linux/mm.h>
#include <linux/module.h>
#include <linux/sched.h>
#include <linux/types.h>
#include <linux/wait.h>

#define CARRY_OFFICIAL "virtax_host"
#define CARRY_RETIRED "virtax_host_old"

/* The three devices of virtax_host, in the order every table here has them. */
enum carry_device { CARRY_CONTROL, CARRY_MEMORY, CARRY_STORAGE, CARRY_DEVICES };

/* One loaded virtax_host: the module, and what the kernel calls it through. */
struct carry_engine {
	struct module *module;
	struct miscdevice *device[CARRY_DEVICES];
	const struct file_operations *files[CARRY_DEVICES];
	const struct vm_operations_struct *mapping;
	/* The devices' names as the module has them, put back once they are free. */
	const char *name[CARRY_DEVICES];
};

/* gate.c */

/*
 * One word: how many are inside, and a bit that says the gate is closed.
 * Closed with nobody counted is a proof that nobody is inside: whoever comes
 * then waits outside, and only what is inside can count itself out.
 */
struct carry_gate {
	const char *name;
	atomic64_t word;
	wait_queue_head_t outside;
	wait_queue_head_t emptied;
	/* When it was last closed, and the longest it has held anyone, in ns. */
	u64 closed_at;
	atomic64_t longest_wait;
	atomic64_t waited;
};

/*
 * What a task inside a gate leaves on its own stack: a word only true at the
 * very address it is at, so that a copy or a leftover never passes for one.
 * It is what tells, in a stack, a call that came through the gate from one
 * that went straight to the module before the gates were there (proof.c).
 */
struct carry_visit {
	unsigned long mark;
};

extern struct carry_gate carry_calls;
extern struct carry_gate carry_faults;

void carry_gates_init(void);
unsigned long carry_mark(const void *at);
void carry_enter(struct carry_gate *gate, struct carry_visit *visit);
bool carry_enter_now(struct carry_gate *gate, struct carry_visit *visit);
void carry_leave(struct carry_gate *gate, struct carry_visit *visit);
void carry_wait_outside(struct carry_gate *gate);
bool carry_close(struct carry_gate *gate, u64 most_us);
u64 carry_open(struct carry_gate *gate);

/* front.c: what the kernel calls while the gates are there. */
extern const struct file_operations carry_files[CARRY_DEVICES];
extern const struct vm_operations_struct carry_mapping;
extern struct carry_engine *carry_behind;

/* adopt.c */
struct carry_hooks {
	struct module *module;
	const struct file_operations *files[CARRY_DEVICES];
	const struct vm_operations_struct *mapping;
};

struct carry_moved {
	u32 files;
	u32 mappings;
	u32 programs;
	u32 rounds;
};

int carry_move_hooks(const struct carry_hooks *from, const struct carry_hooks *to, int left,
		     struct carry_moved *moved);

/* proof.c */
struct carry_proof {
	u32 tasks;
	u32 suspects;
	u32 left;
	u32 looks;
	u64 grace_us;
	u64 look_us;
	char who[TASK_COMM_LEN];
};

int carry_prove_empty(struct module *target, bool through_gates, const struct task_struct *besides,
		      u32 most_ms, struct carry_proof *proof);

/* names.c */
extern bool carry_expecting;
extern struct carry_engine *carry_next;

int carry_names_init(struct carry_engine *next);
void carry_names_exit(void);
int carry_rename_module(struct module *module, const char *name);
int carry_rename_devices(struct carry_engine *engine, const char *suffix);

/* engine.c */
unsigned long carry_symbol(struct module *module, const char *name);
int carry_engine_read(struct carry_engine *engine, struct module *module);

#endif
