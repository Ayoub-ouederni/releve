// SPDX-License-Identifier: GPL-2.0
/* Reads a loaded virtax_host by its own symbol table. Nothing in it is prepared for this. */
#include <linux/ctype.h>
#include <linux/kallsyms.h>
#include <linux/string.h>

#include "carry.h"

/* Zig's C numbers its variables ("Away_keep__1180"), and the number changes with each version. */
static bool carry_numbered(const char *rest)
{
	if (rest[0] != '_' || rest[1] != '_' || !isdigit(rest[2]))
		return false;
	for (rest += 2; isdigit(*rest); rest++)
		;
	return !*rest;
}

/* The address of the module's own `name`, or 0 when it has none, or several. */
unsigned long carry_symbol(struct module *module, const char *name)
{
	size_t length = strlen(name);
	unsigned long found = 0;
	struct mod_kallsyms *table;
	u32 at, count = 0;

	rcu_read_lock();
	table = rcu_dereference(module->kallsyms);
	for (at = 1; table && at < table->num_symtab; at++) {
		const Elf_Sym *symbol = &table->symtab[at];
		const char *has = table->strtab + symbol->st_name;

		if (symbol->st_shndx == SHN_UNDEF || strncmp(has, name, length))
			continue;
		if (has[length] && !carry_numbered(has + length))
			continue;
		found = symbol->st_value;
		count++;
	}
	rcu_read_unlock();
	if (count == 1)
		return found;
	pr_err("virtax_carry: %s has %u symbols called %s, not one\n", module->name, count, name);
	return 0;
}

int carry_engine_read(struct carry_engine *engine, struct module *module)
{
	static const char *const devices[] = { "virtax_control_device", "virtax_memory_device",
					       "virtax_storage_device" };
	static const char *const files[] = { "virtax_control_operations", "virtax_memory_operations",
					     "virtax_storage_operations" };
	int at;

	memset(engine, 0, sizeof(*engine));
	engine->module = module;
	engine->mapping = (void *)carry_symbol(module, "virtax_memory_vm_operations");
	if (!engine->mapping || !engine->mapping->fault || !engine->mapping->page_mkwrite ||
	    !engine->mapping->map_pages || engine->mapping->open || engine->mapping->close)
		return -ENOENT;
	for (at = 0; at < CARRY_DEVICES; at++) {
		const struct file_operations *has, *ours = &carry_files[at];

		engine->device[at] = (void *)carry_symbol(module, devices[at]);
		engine->files[at] = has = (void *)carry_symbol(module, files[at]);
		if (!engine->device[at] || !has)
			return -ENOENT;
		engine->name[at] = engine->device[at]->name;
		/* The front stands for these operations and no others: a module with one more is not known here. */
		if (has->owner != module || !has->unlocked_ioctl || !has->open != !ours->open ||
		    !has->release != !ours->release || !has->mmap != !ours->mmap || !has->read != !ours->read ||
		    !has->write != !ours->write || has->read_iter || has->write_iter || has->poll ||
		    has->compat_ioctl || has->flush || has->llseek || has->mmap_prepare || has->fasync ||
		    has->splice_read || has->splice_write || has->uring_cmd || has->fallocate || has->fsync)
			return -EOPNOTSUPP;
	}
	return 0;
}
