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

#define CARRY_TELL_IT(name, size) { #name, size },
static const struct {
	const char *name;
	/* In bytes; 0 for one whose size is the kernel's to say (a lock, a device). */
	u32 size;
} carry_variables[] = { CARRY_VARIABLES(CARRY_TELL_IT, CARRY_TELL_IT, CARRY_TELL_IT, CARRY_TELL_IT) };

/* What the compiler and the kernel's own macros add to any module. */
static bool carry_of_the_build(const char *name)
{
	static const char *const begins[] = { "__this_module", "__UNIQUE_ID", "__already_done", "__warned", "_rs.",
					      "__key", "__param", "__compound_literal", "descriptor.",
#ifdef CARRY_TESTS
					      /* virtax_host's own test hooks: each module keeps those it has. */
					      "hold_", "held_reader", "fail_", "failed_batches", "steer_slot", "zaps",
					      "vmalloc_heap", "probe_stack", "stack_", "refuse_runs_buffer",
					      "as_loaded_anew",
#endif
	};
	int at;

	for (at = 0; at < ARRAY_SIZE(begins); at++)
		if (!strncmp(name, begins[at], strlen(begins[at])))
			return true;
	return false;
}

/*
 * Finds every variable of the module by its name. Every one it has must be
 * known here, with the size it is known by: the state of a module with one
 * more, or one of another size, is not one this can carry whole.
 */
int carry_engine_variables(struct carry_engine *engine, char *why, int room)
{
	struct module *module = engine->module;
	struct mod_kallsyms *table;
	int error = 0;
	u32 at, which;

	engine->shape = carry_shape_of(module->version);
	if (!engine->shape) {
		scnprintf(why, room, "the layouts of %s %s are not known", module->name,
			  module->version ? module->version : "(no version)");
		return -EOPNOTSUPP;
	}
	memset(engine->variable, 0, sizeof(engine->variable));
	rcu_read_lock();
	table = rcu_dereference(module->kallsyms);
	for (at = 1; table && at < table->num_symtab && !error; at++) {
		const Elf_Sym *symbol = &table->symtab[at];
		const char *has = table->strtab + symbol->st_name;

		if (symbol->st_shndx == SHN_UNDEF || !symbol->st_size ||
		    !(within_module_mem_type(symbol->st_value, module, MOD_DATA) ||
		      within_module_mem_type(symbol->st_value, module, MOD_RO_AFTER_INIT)) ||
		    carry_of_the_build(has))
			continue;
		for (which = 0; which < CARRY_VARIABLE_COUNT; which++) {
			size_t length = strlen(carry_variables[which].name);

			if (!strncmp(has, carry_variables[which].name, length) &&
			    (!has[length] || carry_numbered(has + length)))
				break;
		}
		if (which == CARRY_VARIABLE_COUNT) {
			scnprintf(why, room, "%s has a variable not known here: %s", module->name, has);
			error = -EOPNOTSUPP;
		} else if (engine->variable[which] ||
			   (carry_variables[which].size && carry_variables[which].size != symbol->st_size)) {
			scnprintf(why, room, "%s's %s is not as known: %llu bytes", module->name, has,
				  (u64)symbol->st_size);
			error = -EOPNOTSUPP;
		} else {
			engine->variable[which] = (void *)symbol->st_value;
		}
	}
	rcu_read_unlock();
	for (which = 0; which < CARRY_VARIABLE_COUNT && !error; which++) {
		/* The three that came with 0.1.27. */
		if (engine->variable[which] || which == CARRY_Away_failed_with_last || which == CARRY_Away_started ||
		    which == CARRY_names_load)
			continue;
		scnprintf(why, room, "%s has no %s", module->name, carry_variables[which].name);
		error = -EOPNOTSUPP;
	}
	return error;
}
