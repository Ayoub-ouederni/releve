// SPDX-License-Identifier: GPL-2.0
/*
 * The steps of a relief, one command each, written to /dev/virtax-carry by
 * the `releve` tool; reading it tells where the relief is. Each step either
 * is done whole or leaves things as they were, and has one that undoes it.
 */
#include <linux/delay.h>
#include <linux/file.h>
#include <linux/init.h>
#include <linux/ktime.h>
#include <linux/mutex.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/uaccess.h>

#include "carry.h"

enum carry_state {
	CARRY_ALONE, /* loaded, and before nothing */
	CARRY_BEFORE, /* stands before the module that was there */
	CARRY_RENAMED, /* and that module has given its name up */
	CARRY_HANDED, /* and another, loaded under that name, has the machines */
	/*
	 * The hooks lead past the front again, but a call that came by it has
	 * not ended. The gates count nothing any more: only leaving is left.
	 */
	CARRY_LEAVING,
};

static const char *const carry_states[] = { "alone", "before", "renamed", "handed", "leaving" };

static DEFINE_MUTEX(carry_steps);
static enum carry_state carry_state;
static struct carry_engine carry_old, carry_new;
static struct carry_moved carry_moved;
static struct carry_proof carry_proof, carry_proof_front, carry_proof_old;
static struct carry_handover carry_told;
static u64 carry_shut_worst, carry_shut_refused;
static char carry_trouble[200];
static atomic_t carry_opened = ATOMIC_INIT(0);

static __printf(2, 3) int carry_refuse(int error, const char *format, ...)
{
	va_list arguments;

	va_start(arguments, format);
	vscnprintf(carry_trouble, sizeof(carry_trouble), format, arguments);
	va_end(arguments);
	pr_err("virtax_carry: %s (%d)\n", carry_trouble, error);
	return error;
}

static void carry_hooks_of(struct carry_hooks *hooks, const struct carry_engine *engine)
{
	int at;

	hooks->module = engine->module;
	hooks->mapping = engine->mapping;
	hooks->control = engine->device[CARRY_CONTROL];
	for (at = 0; at < CARRY_DEVICES; at++)
		hooks->files[at] = engine->files[at];
}

static void carry_hooks_front(struct carry_hooks *hooks)
{
	int at;

	hooks->module = THIS_MODULE;
	hooks->mapping = &carry_mapping;
	hooks->control = NULL;
	for (at = 0; at < CARRY_DEVICES; at++)
		hooks->files[at] = &carry_files[at];
}

/* What new opens of the engine's devices are given: the front's operations, or its own. */
static void carry_face(struct carry_engine *engine, bool front)
{
	int at;

	for (at = 0; at < CARRY_DEVICES; at++)
		smp_store_release(&engine->device[at]->fops, front ? &carry_files[at] : engine->files[at]);
}

static const struct task_struct *carry_away_thread(const struct carry_engine *engine)
{
	struct task_struct **thread = (void *)carry_symbol(engine->module, "virtax_away_thread");

	return thread ? READ_ONCE(*thread) : NULL;
}

/*
 * Leads every hook to the module behind, directly, and proves that nobody is
 * in the front any more. The front keeps one reference on itself until then,
 * and has one more for the file this command came by.
 */
static int carry_step_back(void)
{
	struct carry_hooks front, behind;
	struct carry_moved moved = {};
	int error;

	carry_hooks_front(&front);
	carry_hooks_of(&behind, carry_behind);
	carry_face(carry_behind, false);
	error = carry_move_hooks(&front, &behind, 2, &moved);
	if (error)
		return carry_refuse(error, "%d files still go by the front", module_refcount(THIS_MODULE) - 2);
	error = carry_prove_empty(THIS_MODULE, false, NULL, 10000, &carry_proof_front);
	if (error)
		return carry_refuse(error, "%s is still in the front", carry_proof_front.who);
	return 0;
}

static int carry_adopt(int descriptor)
{
	struct carry_hooks front, behind;
	struct module *module;
	struct file *file;
	char why[sizeof(carry_trouble)];
	int error, times;

	if (carry_state != CARRY_ALONE)
		return carry_refuse(-EBUSY, "already before a module");
	file = fget(descriptor);
	if (!file)
		return -EBADF;
	module = file->f_op->owner;
	if (!module || strcmp(module->name, CARRY_OFFICIAL)) {
		fput(file);
		return carry_refuse(-EINVAL, "the file given is not " CARRY_OFFICIAL "'s");
	}
	__module_get(module);
	fput(file);
	error = carry_engine_read(&carry_old, module);
	if (error) {
		module_put(module);
		return carry_refuse(error, CARRY_OFFICIAL " is not one this can stand before");
	}
	error = carry_engine_variables(&carry_old, carry_trouble, sizeof(carry_trouble));
	if (error) {
		module_put(module);
		return error;
	}
	carry_behind = &carry_old;
	__module_get(THIS_MODULE);
	carry_hooks_front(&front);
	carry_hooks_of(&behind, &carry_old);
	memset(&carry_moved, 0, sizeof(carry_moved));
	carry_face(&carry_old, true);
	/* The one reference left is the one just taken, that keeps it loaded. */
	error = carry_move_hooks(&behind, &front, 1, &carry_moved);
	if (error)
		carry_refuse(error, "%d of its files cannot be found", module_refcount(module) - 1);
	/*
	 * A call that went straight in may have left a hook behind it, and that
	 * hook been used since: then the proof is made again. No call goes
	 * straight in any more, so once is enough but for a file opened just then.
	 */
	for (times = 0; !error; times++) {
		u32 before = carry_moved.files + carry_moved.mappings;

		error = carry_prove_empty(module, true, carry_away_thread(&carry_old), 10000, &carry_proof);
		if (error) {
			carry_refuse(error, "%s stays in it by no gate", carry_proof.who);
			break;
		}
		error = carry_move_hooks(&behind, &front, 1, &carry_moved);
		if (error || before == carry_moved.files + carry_moved.mappings)
			break;
		if (times == 5)
			error = carry_refuse(-EAGAIN, "files of its own keep coming");
	}
	if (!error) {
		carry_state = CARRY_BEFORE;
		return 0;
	}
	strscpy(why, carry_trouble, sizeof(why));
	if (carry_step_back() == 0) {
		module_put(module);
		module_put(THIS_MODULE);
	} else {
		carry_state = CARRY_LEAVING;
	}
	strscpy(carry_trouble, why, sizeof(carry_trouble));
	return error;
}

static int carry_give_name_up(void)
{
	int error;

	if (carry_state != CARRY_BEFORE)
		return carry_refuse(-EINVAL, "nothing to rename");
	error = carry_rename_module(carry_old.module, CARRY_RETIRED);
	if (error)
		return carry_refuse(error, "the module keeps its name");
	WRITE_ONCE(carry_expecting, true);
	carry_state = CARRY_RENAMED;
	return 0;
}

static int carry_take_name_back(void)
{
	int error;

	if (carry_state != CARRY_RENAMED || carry_next)
		return carry_refuse(-EINVAL, "the name is not free");
	WRITE_ONCE(carry_expecting, false);
	error = carry_rename_module(carry_old.module, CARRY_OFFICIAL);
	if (error)
		return carry_refuse(error, "the module does not get its name back");
	carry_state = CARRY_BEFORE;
	return 0;
}

/* Everything goes from the module behind to the new one, or back; the front stays before both. */
static int carry_change(struct carry_engine *from, struct carry_engine *to, u32 calls_ms, u32 fail_at,
			void __user *order)
{
	int error = carry_engine_variables(to, carry_trouble, sizeof(carry_trouble));

	if (error)
		return error;
	__module_get(to->module);
	error = carry_hand_over(from, to, calls_ms, fail_at, order, &carry_told, carry_trouble,
				sizeof(carry_trouble));
	if (error && !carry_told.stuck)
		module_put(to->module);
	return error;
}

static int carry_give(u32 calls_ms, u32 fail_at, void __user *order)
{
	int error;

	if (carry_state != CARRY_RENAMED || !carry_next)
		return carry_refuse(-EINVAL, "no new module is loaded");
	error = carry_change(&carry_old, carry_next, calls_ms, fail_at, order);
	if (!error || carry_told.stuck)
		carry_state = CARRY_HANDED;
	return error;
}

static int carry_give_back(u32 calls_ms)
{
	int error;

	if (carry_state != CARRY_HANDED)
		return carry_refuse(-EINVAL, "nothing was handed over");
	error = carry_change(carry_next, &carry_old, calls_ms, 0, NULL);
	if (error)
		return error;
	/* One for the old module's stay was taken at the adoption, and one more just now. */
	module_put(carry_old.module);
	module_put(carry_next->module);
	carry_state = CARRY_RENAMED;
	return 0;
}

/* The new module's devices take the official names, or give them back. */
static int carry_name_devices(bool new)
{
	int error;

	if (carry_state != CARRY_HANDED)
		return carry_refuse(-EINVAL, "nothing was handed over");
	error = carry_rename_devices(new ? &carry_old : carry_next, new ? ".old" : ".new");
	if (!error)
		error = carry_rename_devices(new ? carry_next : &carry_old, "");
	return error ? carry_refuse(error, "the devices keep their names") : 0;
}

/*
 * The front goes: every hook leads straight to the module that has the
 * machines. After a hand-over, nobody must be left in the old module
 * either: it was entered by the gates alone, and those were empty when it
 * changed, but for its own thread and for a worker of the kernel's that may
 * still have been returning from its last work for it. When a call that came
 * by the front does not end, the machines are well where they are, and this
 * may be asked again later.
 */
static int carry_depart(void)
{
	bool handed = carry_next && carry_behind == carry_next;
	struct module *new = handed ? carry_next->module : NULL;
	int error, at;

	if (carry_state != CARRY_BEFORE && carry_state != CARRY_HANDED && carry_state != CARRY_LEAVING)
		return carry_refuse(-EINVAL, "not a time to leave");
	carry_state = CARRY_LEAVING;
	/* Nobody opens the old module's devices any more: it holds nothing. */
	for (at = 0; handed && at < CARRY_DEVICES; at++)
		smp_store_release(&carry_old.device[at]->fops, NULL);
	error = carry_step_back();
	if (error)
		return error;
	if (handed) {
		error = carry_prove_empty(carry_old.module, false, carry_away_thread(&carry_old), 10000,
					  &carry_proof_old);
		if (error)
			return carry_refuse(error, "%s is still in the old module", carry_proof_old.who);
	}
	carry_state = CARRY_ALONE;
	WRITE_ONCE(carry_expecting, false);
	carry_behind = NULL;
	carry_next = NULL;
	module_put(carry_old.module);
	module_put(new);
	module_put(THIS_MODULE);
	return 0;
}

/* Only measures: closes and opens both gates, as a relief does, and changes nothing. */
static int carry_try_gates(int times)
{
	u64 closed;

	if (carry_state == CARRY_ALONE)
		return -EINVAL;
	carry_shut_worst = carry_shut_refused = 0;
	for (; times > 0; times--) {
		if (!carry_close(&carry_calls, 1000000)) {
			carry_shut_refused++;
			continue;
		}
		if (carry_close(&carry_faults, 2000)) {
			closed = carry_open(&carry_faults);
			carry_shut_worst = max(carry_shut_worst, closed);
		} else {
			carry_shut_refused++;
		}
		carry_open(&carry_calls);
		usleep_range(500, 1000);
	}
	return 0;
}

static int carry_command(char *command)
{
	unsigned long long order;
	int number, second;

	carry_trouble[0] = 0;
	if (sscanf(command, "adopt %d", &number) == 1)
		return carry_adopt(number);
	if (sscanf(command, "try-gates %d", &number) == 1)
		return carry_try_gates(number);
	if (!strcmp(command, "rename"))
		return carry_give_name_up();
	if (!strcmp(command, "unrename"))
		return carry_take_name_back();
	if (sscanf(command, "hand-over %d %d %llu", &number, &second, &order) == 3)
		return carry_give(number, second, u64_to_user_ptr(order));
	if (sscanf(command, "hand-back %d", &number) == 1)
		return carry_give_back(number);
	if (!strcmp(command, "name-devices"))
		return carry_name_devices(true);
	if (!strcmp(command, "unname-devices"))
		return carry_name_devices(false);
	if (!strcmp(command, "leave"))
		return carry_depart();
	return -EINVAL;
}

static ssize_t carry_write(struct file *file, const char __user *from, size_t count, loff_t *position)
{
	char command[64];
	int error;

	if (count >= sizeof(command))
		return -EINVAL;
	if (copy_from_user(command, from, count))
		return -EFAULT;
	command[count] = 0;
	mutex_lock(&carry_steps);
	error = carry_command(strim(command));
	mutex_unlock(&carry_steps);
	return error ? error : count;
}

static int carry_tell_proof(char *to, int room, const char *name, const struct carry_proof *proof)
{
	return scnprintf(to, room,
			 "\"%s\": {\"tasks\": %u, \"suspects\": %u, \"left\": %u, \"looks\": %u, \"beside\": %u, \"grace_us\": %llu, \"look_us\": %llu},\n",
			 name, proof->tasks, proof->suspects, proof->left, proof->looks, proof->beside,
			 proof->grace_us, proof->look_us);
}

static ssize_t carry_read(struct file *file, char __user *to, size_t count, loff_t *position)
{
	const int room = PAGE_SIZE;
	char *text = kmalloc(room, GFP_KERNEL), *odd;
	ssize_t answer;
	int at = 0;

	if (!text)
		return -ENOMEM;
	mutex_lock(&carry_steps);
	/* It may hold a task's name, which may be anything: this must stay JSON. */
	for (odd = carry_trouble; *odd; odd++)
		if (*odd == '"' || *odd == '\\' || *odd < ' ')
			*odd = '?';
	at += scnprintf(text + at, room - at, "{\"state\": \"%s\", \"next\": %s, \"trouble\": \"%s\",\n",
			carry_states[carry_state], carry_next ? "true" : "false", carry_trouble);
	at += scnprintf(text + at, room - at,
			"\"moved\": {\"files\": %u, \"mappings\": %u, \"programs\": %u, \"rounds\": %u},\n",
			carry_moved.files, carry_moved.mappings, carry_moved.programs, carry_moved.rounds);
	if (carry_state == CARRY_HANDED)
		at += scnprintf(text + at, room - at, "\"layers_now\": %u,\n", carry_layers_now(carry_behind));
	at += carry_tell_proof(text + at, room - at, "proof", &carry_proof);
	at += carry_tell_proof(text + at, room - at, "proof_front", &carry_proof_front);
	at += carry_tell_proof(text + at, room - at, "proof_old", &carry_proof_old);
	at += scnprintf(text + at, room - at,
			"\"handover\": {\"memories\": %u, \"regions\": %u, \"layers\": %u, \"reshaped\": %u, \"calls_shut_us\": %llu, \"faults_shut_ns\": %llu, \"settle_us\": %llu, \"build_us\": %llu, \"bitmap_bytes\": %llu, \"pages_held\": %llu, \"pages_away\": %llu, \"calls_tries\": %u, \"faults_tries\": %u, \"faults_vain_ns\": %llu},\n",
			carry_told.memories, carry_told.regions, carry_told.layers, carry_told.reshaped,
			carry_told.calls_shut_us, carry_told.faults_shut_ns, carry_told.settle_us, carry_told.build_us,
			carry_told.bitmap_bytes, carry_told.pages_held, carry_told.pages_away, carry_told.calls_tries, carry_told.faults_tries,
			carry_told.faults_vain_ns);
	at += scnprintf(text + at, room - at,
			"\"gates\": {\"shut_worst_ns\": %llu, \"refused\": %llu, \"faults_waited\": %lld, \"fault_longest_ns\": %lld, \"calls_waited\": %lld, \"call_longest_ns\": %lld}}\n",
			carry_shut_worst, carry_shut_refused, atomic64_read(&carry_faults.waited),
			atomic64_read(&carry_faults.longest_wait), atomic64_read(&carry_calls.waited),
			atomic64_read(&carry_calls.longest_wait));
	mutex_unlock(&carry_steps);
	answer = simple_read_from_buffer(to, count, position, text, at);
	kfree(text);
	return answer;
}

/* One at a time: the references counted at the departure are known. */
static int carry_open_device(struct inode *inode, struct file *file)
{
	return atomic_cmpxchg(&carry_opened, 0, 1) ? -EBUSY : 0;
}

static int carry_close_device(struct inode *inode, struct file *file)
{
	atomic_set(&carry_opened, 0);
	return 0;
}

static const struct file_operations carry_operations = {
	.owner = THIS_MODULE,
	.open = carry_open_device,
	.release = carry_close_device,
	.read = carry_read,
	.write = carry_write,
	.llseek = default_llseek,
};

static struct miscdevice carry_device = {
	.minor = MISC_DYNAMIC_MINOR,
	.name = "virtax-carry",
	.fops = &carry_operations,
	.mode = 0600,
};

static int __init carry_init(void)
{
	int error;

	carry_gates_init();
	error = carry_names_init(&carry_new);
	if (error)
		return error;
	error = misc_register(&carry_device);
	if (error)
		carry_names_exit();
	return error;
}

/* Reached only alone: before a module, this holds a reference on itself. */
static void __exit carry_exit(void)
{
	misc_deregister(&carry_device);
	carry_names_exit();
	rcu_barrier();
}

module_init(carry_init);
module_exit(carry_exit);
#ifdef CARRY_TESTS
unsigned int carry_wrong;
module_param_named(wrong, carry_wrong, uint, 0444);
MODULE_PARM_DESC(wrong, "for tests: what it gets wrong: 1 below, 2 zero, 3 written, 4 held, 5 interrupts see nothing");
#endif

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Stands before virtax_host while it is changed under running machines");
