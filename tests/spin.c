// SPDX-License-Identifier: GPL-2.0
/*
 * Never gives its processor up: in a program's own code (user), inside the
 * kernel (kernel), or in a virtual machine (guest, x86-64 with /dev/kvm).
 *   usage: spin user|kernel|guest
 */
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/random.h>
#ifdef __x86_64__
#include <linux/kvm.h>

static void need(long right, const char *what)
{
	if (right < 0) {
		perror(what);
		exit(1);
	}
}

/* One processor, one page, and in it a jump to itself. */
static void guest(void)
{
	int kvm = open("/dev/kvm", O_RDWR), machine, processor;
	char *memory = mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
	struct kvm_userspace_memory_region region = { .guest_phys_addr = 0x1000, .memory_size = 4096,
						      .userspace_addr = (unsigned long)memory };
	struct kvm_sregs segments;
	struct kvm_regs registers = { .rip = 0x1000, .rflags = 2 };

	need(kvm, "/dev/kvm");
	memcpy(memory, "\xeb\xfe", 2);
	need(machine = ioctl(kvm, KVM_CREATE_VM, 0), "a machine");
	need(ioctl(machine, KVM_SET_USER_MEMORY_REGION, &region), "its memory");
	need(processor = ioctl(machine, KVM_CREATE_VCPU, 0), "its processor");
	need(ioctl(processor, KVM_GET_SREGS, &segments), "its segments");
	segments.cs.base = segments.cs.selector = 0;
	need(ioctl(processor, KVM_SET_SREGS, &segments), "its segments");
	need(ioctl(processor, KVM_SET_REGS, &registers), "its registers");
	for (;;)
		need(ioctl(processor, KVM_RUN, 0), "a run");
}
#endif

int main(int count, char **words)
{
	static char room[32 << 20];

	if (count == 2 && !strcmp(words[1], "user"))
		for (;;)
			__asm__ volatile("");
	if (count == 2 && !strcmp(words[1], "kernel"))
		for (;;)
			(void)!getrandom(room, sizeof(room), 0);
#ifdef __x86_64__
	if (count == 2 && !strcmp(words[1], "guest"))
		guest();
#endif
	return 2;
}
