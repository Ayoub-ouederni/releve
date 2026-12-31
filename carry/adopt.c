// SPDX-License-Identifier: GPL-2.0
/*
 * Moves every hook from one module to another while the machines run: the
 * operations of open files and those of mappings. Nobody is stopped. A
 * pointer is changed under what keeps its holder alive (the table's lock for
 * a file, the mm's lock for a mapping), and a task that read it just before
 * goes on in the module it read: such tasks are what proof.c looks for.
 */
#include <linux/delay.h>
#include <linux/fdtable.h>
#include <linux/sched/mm.h>
#include <linux/sched/signal.h>
#include <linux/sched/task.h>
#include <linux/xarray.h>

#include "carry.h"

#define CARRY_ROUNDS 200

struct carry_move {
	const struct carry_hooks *from;
	const struct carry_hooks *to;
	struct carry_moved *moved;
};

/* The caller keeps the file alive: a reference, or the lock of a table it is in. */
static void carry_move_file(const struct carry_move *move, struct file *file)
{
	const struct file_operations *has = READ_ONCE(file->f_op);
	int at;

	for (at = 0; at < CARRY_DEVICES; at++) {
		if (has != move->from->files[at])
			continue;
		/* An open file is a reference to its operations' module, given back when it closes. */
		__module_get(move->to->module);
		if (cmpxchg(&file->f_op, has, move->to->files[at]) == has) {
			if (at == CARRY_CONTROL)
				WRITE_ONCE(file->private_data, move->to->control);
			module_put(move->from->module);
			move->moved->files++;
		} else {
			module_put(move->to->module);
		}
		return;
	}
}

static int carry_move_descriptor(const void *context, struct file *file, unsigned int descriptor)
{
	carry_move_file(context, file);
	return 0;
}

static void carry_move_mappings(const struct carry_move *move, struct mm_struct *mm)
{
	struct vm_area_struct *vma;
	bool any = false;
	VMA_ITERATOR(iterator, mm, 0);

	/*
	 * Reading is enough: mappings neither come, go nor split meanwhile, and
	 * a fault under its VMA's lock alone reads whole operations, the ones
	 * before or the ones after, which do the same.
	 */
	mmap_read_lock(mm);
	for_each_vma(iterator, vma) {
		if (vma->vm_ops == move->from->mapping) {
			WRITE_ONCE(vma->vm_ops, move->to->mapping);
			move->moved->mappings++;
			any = true;
		}
		/* A mapping may be all that holds its file, its descriptor long closed. */
		if (vma->vm_file)
			carry_move_file(move, vma->vm_file);
	}
	mmap_read_unlock(mm);
	move->moved->programs += any;
}

/* Every address space of the system once, whichever of its tasks still has it. */
static int carry_every_mm(struct xarray *found)
{
	struct task_struct *process, *task;
	int error = 0;

	rcu_read_lock();
	for_each_process_thread(process, task) {
		struct mm_struct *mm = READ_ONCE(task->mm);

		if (!mm || xa_load(found, (unsigned long)mm))
			continue;
		mm = get_task_mm(task);
		if (!mm)
			continue;
		error = xa_insert(found, (unsigned long)mm, mm, GFP_ATOMIC);
		if (error) {
			mmput_async(mm);
			if (error != -EBUSY)
				break;
			error = 0;
		}
	}
	rcu_read_unlock();
	return error;
}

static int carry_move_once(const struct carry_move *move)
{
	struct task_struct *process, *task;
	struct mm_struct *mm;
	unsigned long index;
	DEFINE_XARRAY(found);
	int error;

	/* Files first: a mapping made from then on is made by the new operations. */
	rcu_read_lock();
	for_each_process_thread(process, task) {
		task_lock(task);
		if (task->files)
			iterate_fd(task->files, 0, carry_move_descriptor, move);
		task_unlock(task);
	}
	rcu_read_unlock();
	error = carry_every_mm(&found);
	xa_for_each(&found, index, mm) {
		if (!error)
			carry_move_mappings(move, mm);
		mmput(mm);
		cond_resched();
	}
	xa_destroy(&found);
	return error;
}

/*
 * Moves until a whole round finds nothing and the module left has no more
 * references than `left`: each of its open files is one, so none is anywhere
 * this did not look (on its way over a socket, held by an io_uring).
 */
int carry_move_hooks(const struct carry_hooks *from, const struct carry_hooks *to, int left,
		     struct carry_moved *moved)
{
	struct carry_move move = { .from = from, .to = to, .moved = moved };
	int error;

	for (; moved->rounds < CARRY_ROUNDS; moved->rounds++) {
		u32 before = moved->files + moved->mappings;

		error = carry_move_once(&move);
		if (error)
			return error;
		if (before == moved->files + moved->mappings && module_refcount(from->module) == left)
			return 0;
		if (moved->rounds > 2)
			usleep_range(5000, 10000);
	}
	return -EBUSY;
}
