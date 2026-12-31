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

/*
 * Every variable virtax_host has, and what becomes of it when another
 * virtax_host takes over:
 *   MOVED   goes to the new module as it is, and is as in a module just
 *           loaded in the old one;
 *   EMPTY   must be nothing in the old one first (all of its bytes 0);
 *   OWN     stays: each module has its own, or it is only a scratch;
 *   APART   has a rule of its own (state.c).
 * A module that has a variable not named here is refused: what it means is
 * not known. `since` marks those only some releases have.
 */
#define CARRY_VARIABLES(moved, empty, own, apart)                                                                 \
	apart(Memory_all, 8) apart(Region_all, 8) moved(Layer_all, 8) empty(Layer_gone, 8)                        \
	moved(Away_file, 8) moved(Away_reader, 8) moved(Away_states, 8) moved(Away_slots, 8) moved(Away_used, 8)  \
	moved(Away_path, 4096) apart(Away_keep, 8) moved(Away_cursor, 8) moved(Away_hand, 8) moved(Away_hint, 8)  \
	moved(Away_pass_began, 8) moved(Away_failed_at, 8)                                                        \
	empty(Away_pending_len, 8) empty(Away_draining_len, 8) empty(Away_flushing, 8) empty(Away_reading, 8)     \
	empty(Away_drain_active, 1) empty(Away_failed_with_last, 1)                                               \
	own(Away_begun, 8) own(Away_ended, 8) own(Away_last_evicted, 8) own(Away_pending, 24576)                  \
	own(Away_draining, 24576) own(Away_sorted, 8192) own(Away_first_slots, 8192) own(Away_last_slots, 8192)   \
	own(Away_ranges, 8) own(Away_run, 512) own(Away_shared_by, 2048) own(Away_started, 4)                     \
	apart(names_made, 8) own(names_load, 8)                                                                   \
	moved(virtax_held, 8) apart(virtax_writing, 8) apart(virtax_zero, 8) apart(virtax_kept, 65536)            \
	empty(virtax_away_writers, 4) apart(virtax_away_generation, 8) apart(virtax_away_kicked, 4)               \
	apart(virtax_away_flushing, 4) own(virtax_away_full, 4) apart(virtax_away_thread, 8)                      \
	apart(virtax_away_work_queue, 0) apart(virtax_away_room_queue, 0) own(virtax_kept_lock, 0)                \
	apart(virtax_mutex, 0) own(virtax_taking, 0) apart(virtax_mount, 8) own(virtax_fs, 0)                     \
	own(virtax_control_device, 0) own(virtax_memory_device, 0) own(virtax_storage_device, 0)                  \
	own(abi, 4) own(copies_outside_locks, 1)

#define CARRY_NAME_IT(name, size) CARRY_##name,
enum carry_variable {
	CARRY_VARIABLES(CARRY_NAME_IT, CARRY_NAME_IT, CARRY_NAME_IT, CARRY_NAME_IT) CARRY_VARIABLE_COUNT
};

/* Without it a module's variables have no names once it is loaded, and nothing here could find them. */
#ifndef CONFIG_KALLSYMS_ALL
#error "releve needs a kernel built with CONFIG_KALLSYMS_ALL=y (Debian's, Ubuntu's and Fedora's are)"
#endif

struct carry_shape;

/* One loaded virtax_host: the module, and what the kernel calls it through. */
struct carry_engine {
	struct module *module;
	struct miscdevice *device[CARRY_DEVICES];
	const struct file_operations *files[CARRY_DEVICES];
	const struct vm_operations_struct *mapping;
	/* The devices' names as the module has them, put back once they are free. */
	const char *name[CARRY_DEVICES];
	/* Where each of its variables is, NULL for one its release does not have. */
	void *variable[CARRY_VARIABLE_COUNT];
	const struct carry_shape *shape;
};

/*
 * What the tests' relay gets wrong when it is told to, each to show that the
 * tests see it. The relay a host gets has none of this.
 */
#ifdef CARRY_TESTS
enum carry_wrongs { CARRY_WRONG_below = 1, CARRY_WRONG_zero, CARRY_WRONG_written, CARRY_WRONG_held,
		    CARRY_WRONG_blind };
extern unsigned int carry_wrong;
#define carry_gets_wrong(what) (carry_wrong == CARRY_WRONG_##what)
#else
#define carry_gets_wrong(what) false
#endif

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
bool carry_close_empty(struct carry_gate *gate, u64 most_us);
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
	/* What the kernel leaves in a control file's private_data; virtax_host never reads it. */
	struct miscdevice *control;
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
	/* Looks taken from a thread put in the task's place. */
	u32 beside;
	u64 grace_us;
	u64 look_us;
	char who[TASK_COMM_LEN];
};

bool carry_sleeps_in(struct task_struct *task, struct module *module, unsigned long function);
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
int carry_engine_variables(struct carry_engine *engine, char *why, int room);

/* state.c */
struct carry_handover {
	u32 memories, regions, layers, reshaped;
	u64 calls_shut_us, faults_shut_ns, settle_us, build_us;
	u64 bitmap_bytes, pages_held, pages_away;
	u32 calls_tries, faults_tries;
	/* The longest the machines' gate was closed for nothing: somebody inside did not leave in time. */
	u64 faults_vain_ns;
	/* The new module has the machines although it refused the put-away order. */
	bool stuck;
};

const struct carry_shape *carry_shape_of(const char *version);
u32 carry_layers_now(const struct carry_engine *engine);
int carry_hand_over(struct carry_engine *from, struct carry_engine *to, u32 calls_ms, u32 fail_at,
		    void __user *order, struct carry_handover *told, char *why, int room);

#endif
