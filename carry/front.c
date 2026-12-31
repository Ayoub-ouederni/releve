// SPDX-License-Identifier: GPL-2.0
/*
 * The front: the operations the kernel calls while the relief lasts. Each
 * goes in by a gate, calls the same operation of the module that is behind,
 * and leaves. Nothing here knows what a region or a layer is.
 */
#include <linux/pagemap.h>

#include "carry.h"

/* Changed only with both gates closed and nobody inside. */
struct carry_engine *carry_behind;

/*
 * A file's calls. mmap and open go by the faults' gate instead: mmap comes
 * with its process's mmap_lock held for writing, which a call inside the
 * calls' gate may need to reach its caller's memory, and open with the
 * kernel's lock of every misc device held, /dev/kvm's included. Both do no
 * more in the module than write a field, and that gate is never closed long.
 */
#define CARRY_IOCTL(device, which)                                                                                \
	static long carry_##device##_ioctl(struct file *file, unsigned int command, unsigned long argument)       \
	{                                                                                                         \
		struct carry_visit visit;                                                                         \
		long answer;                                                                                      \
                                                                                                                  \
		carry_enter(&carry_calls, &visit);                                                                \
		answer = carry_behind->files[which]->unlocked_ioctl(file, command, argument);                     \
		carry_leave(&carry_calls, &visit);                                                                \
		return answer;                                                                                    \
	}

#define CARRY_OPEN(device, which)                                                                                 \
	static int carry_##device##_open(struct inode *inode, struct file *file)                                  \
	{                                                                                                         \
		struct carry_visit visit;                                                                         \
		int answer;                                                                                       \
                                                                                                                  \
		carry_enter(&carry_faults, &visit);                                                               \
		answer = carry_behind->files[which]->open(inode, file);                                           \
		carry_leave(&carry_faults, &visit);                                                               \
		return answer;                                                                                    \
	}

#define CARRY_RELEASE(device, which)                                                                              \
	static int carry_##device##_release(struct inode *inode, struct file *file)                               \
	{                                                                                                         \
		struct carry_visit visit;                                                                         \
		int answer;                                                                                       \
                                                                                                                  \
		carry_enter(&carry_calls, &visit);                                                                \
		answer = carry_behind->files[which]->release(inode, file);                                        \
		carry_leave(&carry_calls, &visit);                                                                \
		return answer;                                                                                    \
	}

CARRY_IOCTL(control, CARRY_CONTROL)
CARRY_IOCTL(memory, CARRY_MEMORY)
CARRY_IOCTL(storage, CARRY_STORAGE)
CARRY_OPEN(memory, CARRY_MEMORY)
CARRY_OPEN(storage, CARRY_STORAGE)
CARRY_RELEASE(memory, CARRY_MEMORY)
CARRY_RELEASE(storage, CARRY_STORAGE)

static int carry_memory_mmap(struct file *file, struct vm_area_struct *vma)
{
	struct carry_visit visit;
	int answer;

	carry_enter(&carry_faults, &visit);
	answer = carry_behind->files[CARRY_MEMORY]->mmap(file, vma);
	if (vma->vm_ops == carry_behind->mapping)
		vma->vm_ops = &carry_mapping;
	carry_leave(&carry_faults, &visit);
	return answer;
}

static ssize_t carry_storage_read(struct file *file, char __user *to, size_t count, loff_t *position)
{
	struct carry_visit visit;
	ssize_t answer;

	carry_enter(&carry_calls, &visit);
	answer = carry_behind->files[CARRY_STORAGE]->read(file, to, count, position);
	carry_leave(&carry_calls, &visit);
	return answer;
}

static ssize_t carry_storage_write(struct file *file, const char __user *from, size_t count, loff_t *position)
{
	struct carry_visit visit;
	ssize_t answer;

	carry_enter(&carry_calls, &visit);
	answer = carry_behind->files[CARRY_STORAGE]->write(file, from, count, position);
	carry_leave(&carry_calls, &visit);
	return answer;
}

/*
 * A machine touches a page while the gate is closed. Where the kernel lets a
 * fault drop its lock and come again, it does so and waits outside, holding
 * nothing; a fault that may come again but not drop its lock (RETRY_NOWAIT)
 * comes again at once; any other waits where it is. page_mkwrite never
 * answers RETRY: the kernel would take it for a success.
 */
static vm_fault_t carry_fault(struct vm_fault *vmf)
{
	struct carry_visit visit;
	vm_fault_t answer;

	if (!carry_enter_now(&carry_faults, &visit)) {
		if (vmf->flags & FAULT_FLAG_ALLOW_RETRY) {
			if (!(vmf->flags & FAULT_FLAG_RETRY_NOWAIT)) {
				release_fault_lock(vmf);
				carry_wait_outside(&carry_faults);
			}
			return VM_FAULT_RETRY;
		}
		carry_enter(&carry_faults, &visit);
	}
	answer = carry_behind->mapping->fault(vmf);
	carry_leave(&carry_faults, &visit);
	return answer;
}

static vm_fault_t carry_mkwrite(struct vm_fault *vmf)
{
	struct carry_visit visit;
	vm_fault_t answer;

	carry_enter(&carry_faults, &visit);
	answer = carry_behind->mapping->page_mkwrite(vmf);
	carry_leave(&carry_faults, &visit);
	return answer;
}

/* Maps nothing, as virtax_host's own: its being here keeps faults under the VMA's lock alone. */
static vm_fault_t carry_map_pages(struct vm_fault *vmf, pgoff_t start, pgoff_t end)
{
	return 0;
}

const struct vm_operations_struct carry_mapping = {
	.fault = carry_fault,
	.map_pages = carry_map_pages,
	.page_mkwrite = carry_mkwrite,
};

const struct file_operations carry_files[CARRY_DEVICES] = {
	[CARRY_CONTROL] = {
		.owner = THIS_MODULE,
		.unlocked_ioctl = carry_control_ioctl,
	},
	[CARRY_MEMORY] = {
		.owner = THIS_MODULE,
		.open = carry_memory_open,
		.release = carry_memory_release,
		.unlocked_ioctl = carry_memory_ioctl,
		.mmap = carry_memory_mmap,
	},
	[CARRY_STORAGE] = {
		.owner = THIS_MODULE,
		.open = carry_storage_open,
		.release = carry_storage_release,
		.unlocked_ioctl = carry_storage_ioctl,
		.read = carry_storage_read,
		.write = carry_storage_write,
	},
};
