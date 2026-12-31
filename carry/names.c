// SPDX-License-Identifier: GPL-2.0
/*
 * The names. The new module takes the old one's: the kernel loads no module
 * under a name another has, so the old one gives its own up first, and the
 * official file is then loaded as it is. Its devices are registered beside
 * the old ones' under a passing name, so that /dev/virtax-control never
 * stops being there; `releve` exchanges the nodes in one step (renameat2)
 * once the new module has the machines, and the devices' names follow.
 */
#include <linux/device.h>
#include <linux/kernfs.h>
#include <linux/kobject.h>
#include <linux/notifier.h>
#include <linux/string.h>
#include <linux/sysfs.h>

#include "carry.h"

static const char *const carry_passing[CARRY_DEVICES] = { "virtax-control.new", "virtax-memory.new",
							   "virtax-storage.new" };

/* A module named virtax_host is awaited: the one to come after the one behind. */
bool carry_expecting;
struct carry_engine *carry_next;

static struct carry_engine *carry_room;

/*
 * On a kernel that shows modules' type information, the old module's is
 * still under the name it had, and the new one's would be refused its place,
 * with a warning. It goes first; the old module misses nothing by it.
 */
static void carry_free_type_name(const char *name)
{
	struct kernfs_node *types = kernfs_find_and_get_ns(kernel_kobj->sd, "btf", NULL);
	struct bin_attribute file = { .attr.name = name };
	struct kobject directory = { .sd = types };

	if (!types)
		return;
	sysfs_remove_bin_file(&directory, &file);
	kernfs_put(types);
}

static int carry_module_event(struct notifier_block *block, unsigned long event, void *data)
{
	struct module *module = data;
	int error, at;

	if (event == MODULE_STATE_GOING && carry_next && carry_next->module == module) {
		carry_next = NULL;
		return NOTIFY_OK;
	}
	if (event != MODULE_STATE_COMING || !READ_ONCE(carry_expecting) || strcmp(module->name, CARRY_OFFICIAL))
		return NOTIFY_DONE;
	carry_free_type_name(CARRY_OFFICIAL);
	/* Its code has not run yet: what it is about to register is still to be chosen. */
	error = carry_engine_read(carry_room, module);
	if (error) {
		pr_err("virtax_carry: the module being loaded is not one this can stand before (%d)\n", error);
		return notifier_from_errno(error);
	}
	for (at = 0; at < CARRY_DEVICES; at++) {
		carry_room->device[at]->name = carry_passing[at];
		carry_room->device[at]->fops = &carry_files[at];
	}
	carry_next = carry_room;
	return NOTIFY_OK;
}

static struct notifier_block carry_modules = {
	.notifier_call = carry_module_event,
	/* Before the kernel's own, which shows the module's types. */
	.priority = 1,
};

int carry_names_init(struct carry_engine *next)
{
	carry_room = next;
	return register_module_notifier(&carry_modules);
}

void carry_names_exit(void)
{
	unregister_module_notifier(&carry_modules);
}

/* The name in /sys/module, and the one the kernel knows the module by. */
int carry_rename_module(struct module *module, const char *name)
{
	int error = kobject_rename(&module->mkobj.kobj, name);

	if (error)
		return error;
	strscpy(module->name, name, sizeof(module->name));
	return 0;
}

/* Names the engine's three devices `<official name><suffix>`; all of them, or none. */
int carry_rename_devices(struct carry_engine *engine, const char *suffix)
{
	char was[CARRY_DEVICES][32], name[32];
	int at, error = 0;

	for (at = 0; at < CARRY_DEVICES; at++) {
		struct device *device = engine->device[at]->this_device;

		strscpy(was[at], dev_name(device), sizeof(was[at]));
		snprintf(name, sizeof(name), "%s%s", engine->name[at], suffix);
		error = device_rename(device, name);
		if (error)
			break;
		engine->device[at]->name = engine->name[at];
	}
	if (!error)
		return 0;
	while (--at >= 0)
		device_rename(engine->device[at]->this_device, was[at]);
	return error;
}
