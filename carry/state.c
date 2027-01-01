// SPDX-License-Identifier: GPL-2.0
/*
 * The hand-over: everything virtax_host holds for the running machines goes
 * from one loaded module to another, and is written anew where the two do
 * not shape it alike.
 *
 * Machines run through all of it but the last step, and that one only holds
 * up a machine that touches, just then, a page it has no mapping of. All
 * that takes time is done before: the pages on their way to the put-away
 * file are waited for, and every structure to be reshaped is written beside
 * the old one. What is left for the last step is to change some pointers
 * and copy the bitmaps that a fault may still have changed.
 */
#include <linux/delay.h>
#include <linux/fs.h>
#include <linux/ioctl.h>
#include <linux/ktime.h>
#include <linux/mount.h>
#include <linux/mutex.h>
#include <linux/sizes.h>
#include <linux/slab.h>
#include <linux/uaccess.h>
#include <linux/xarray.h>

#include "carry.h"
#include "layouts.h"

#define CARRY_FIELD_NAME(name, size) CARRY_REGION_##name,
enum carry_region_field { CARRY_REGION_FIELDS(CARRY_FIELD_NAME) CARRY_REGION_FIELD_COUNT };

#define CARRY_FIELD_SIZE(name, size) size,
static const u8 carry_region_sizes[] = { CARRY_REGION_FIELDS(CARRY_FIELD_SIZE) };

struct carry_shape {
	u16 size;
	s16 at[CARRY_REGION_FIELD_COUNT];
};

static const struct carry_shape carry_shapes[] = { CARRY_SHAPES };

static const struct {
	const char *version;
	u8 shape;
} carry_releases[] = { CARRY_RELEASES };

#define CARRY_NO_LIMIT U64_MAX
#define CARRY_IS_MOVED(name, size) [CARRY_##name] = size,
#define CARRY_IS_NOT(name, size)
static const u32 carry_moved_sizes[CARRY_VARIABLE_COUNT] = {
	CARRY_VARIABLES(CARRY_IS_MOVED, CARRY_IS_NOT, CARRY_IS_NOT, CARRY_IS_NOT)
};
static const u32 carry_empty_sizes[CARRY_VARIABLE_COUNT] = {
	CARRY_VARIABLES(CARRY_IS_NOT, CARRY_IS_MOVED, CARRY_IS_NOT, CARRY_IS_NOT)
};

const struct carry_shape *carry_shape_of(const char *version)
{
	int at;

	for (at = 0; version && at < ARRAY_SIZE(carry_releases); at++)
		if (!strcmp(version, carry_releases[at].version))
			return &carry_shapes[carry_releases[at].shape];
	return NULL;
}

#define carry_the(engine, name, type) (*(type *)(engine)->variable[CARRY_##name])

static void *carry_pointer(const void *object, int at)
{
	return READ_ONCE(*(void **)(object + at));
}

static u32 carry_word(const void *object, int at)
{
	return READ_ONCE(*(u32 *)(object + at));
}

static void *carry_region_at(const struct carry_shape *shape, void *region, enum carry_region_field field)
{
	return region + shape->at[field];
}

#define carry_region(shape, region, field, type) (*(type *)carry_region_at(shape, region, CARRY_REGION_##field))

/* One region written anew: `old` is let go of once the hand-over is done. */
struct carry_reshaped {
	void *old, *new;
	u64 *old_bits, *new_bits;
	size_t bytes;
};

struct carry_work {
	struct carry_engine *from, *to;
	struct carry_handover *told;
	struct carry_reshaped *regions;
	u32 region_count;
	/* Each memory whose list of regions begins elsewhere now, and where. */
	struct { void *memory, *regions; } *heads;
	u32 head_count;
	void *first_region;
	u64 keep;
	/* When a write to the put-away file last failed, and what is said of it meanwhile (carry_hold_back). */
	u64 failed_at, told_failed_at;
	/* All that stopped it is a machine's touch that did not end in time. */
	bool in_the_way;
	char *why;
	int room;
};

static __printf(3, 4) int carry_not(struct carry_work *work, int error, const char *format, ...)
{
	va_list arguments;

	va_start(arguments, format);
	vscnprintf(work->why, work->room, format, arguments);
	va_end(arguments);
	return error;
}

static bool carry_all_zero(const struct carry_engine *engine, const u32 *sizes)
{
	int which;

	for (which = 0; which < CARRY_VARIABLE_COUNT; which++)
		if (sizes[which] && engine->variable[which] &&
		    memchr_inv(engine->variable[which], 0, sizes[which]))
			return false;
	return true;
}

/* Pages kept by slot until their batch is written: none. An empty place keeps its last slot's number. */
static bool carry_keeps_none(const struct carry_engine *engine)
{
	const struct { u64 slot; struct page *page; } *kept = engine->variable[CARRY_virtax_kept];
	u32 at;

	for (at = 0; at < 4096; at++)
		if (READ_ONCE(kept[at].page))
			return false;
	return true;
}

/* As a module just loaded, or one everything was taken from. */
static bool carry_holds_nothing(const struct carry_engine *engine)
{
	return carry_all_zero(engine, carry_moved_sizes) && carry_all_zero(engine, carry_empty_sizes) &&
	       carry_keeps_none(engine) &&
	       !carry_the(engine, Memory_all, void *) && !carry_the(engine, Region_all, void *) &&
	       carry_the(engine, Away_keep, u64) == CARRY_NO_LIMIT;
}

static struct super_block *carry_super(const struct carry_engine *engine)
{
	return carry_the(engine, virtax_mount, struct vfsmount *)->mnt_sb;
}

/*
 * Walks all the module holds and checks what must be true of it, by the
 * layout it is thought to have: were the layout another, this would not add
 * up. Both the module's lock and the calls' gate are held.
 */
static int carry_sound(struct carry_work *work)
{
	struct carry_engine *engine = work->from;
	const struct carry_shape *shape = engine->shape;
	struct super_block *super = carry_super(engine), *other = carry_super(work->to);
	void *memory, *region, *layer;
	u32 mapped = 0, placed = 0;

	for (layer = carry_the(engine, Layer_all, void *); layer; layer = carry_pointer(layer, CARRY_LAYER_NEXT)) {
		if (READ_ONCE(*(u8 *)(layer + CARRY_LAYER_LISTED)) != 1 || !carry_word(layer, CARRY_LAYER_REFS) ||
		    carry_word(layer, CARRY_LAYER_MERGING) || !carry_pointer(layer, CARRY_LAYER_STORE))
			return carry_not(work, -EUCLEAN, "layer %u is not one", work->told->layers);
		work->told->layers++;
	}
	for (region = carry_the(engine, Region_all, void *); region;
	     region = carry_region(shape, region, next, void *)) {
		u64 pages = carry_region(shape, region, pages, u64), words = carry_region(shape, region, words, u64);
		u64 *written = carry_region(shape, region, written, u64 *);
		void *chain = carry_region(shape, region, chain, void *);
		u32 depth = carry_word(chain, CARRY_CHAIN_DEPTH);

		if (words != DIV_ROUND_UP(pages, 64) || carry_region(shape, region, writable, u64 *) != written + words ||
		    (shape->at[CARRY_REGION_below] >= 0 &&
		     carry_region(shape, region, below, u64 *) != written + 2 * words) ||
		    !carry_region(shape, region, table, void *) || !depth || depth > CARRY_CHAIN_MOST ||
		    carry_region(shape, region, pins, u32) || carry_region(shape, region, listing, u32) ||
		    carry_region(shape, region, writing, u32) ||
		    (shape->at[CARRY_REGION_freezing] >= 0 && carry_region(shape, region, freezing, u32)))
			return carry_not(work, -EUCLEAN, "region %u is not one, or a call is in it", work->told->regions);
		mapped += carry_region(shape, region, memory, void *) != NULL;
		work->told->regions++;
	}
	for (memory = carry_the(engine, Memory_all, void *); memory;
	     memory = carry_pointer(memory, CARRY_MEMORY_NEXT)) {
		struct inode *inode = carry_pointer(memory, CARRY_MEMORY_INODE);

		if ((inode->i_sb != super && inode->i_sb != other) || carry_word(memory, CARRY_MEMORY_LAYING))
			return carry_not(work, -EUCLEAN, "memory %u is not one, or a call is in it", work->told->memories);
		for (region = carry_pointer(memory, CARRY_MEMORY_REGIONS); region;
		     region = carry_region(shape, region, sibling, void *)) {
			if (carry_region(shape, region, memory, void *) != memory || placed++ > mapped)
				return carry_not(work, -EUCLEAN, "a region of memory %u is another's",
						 work->told->memories);
		}
		work->told->memories++;
	}
	if (placed != mapped)
		return carry_not(work, -EUCLEAN, "%u regions are in a memory, %u are found there", mapped, placed);
	return 0;
}

/* How many layers a module has now, by its own list. */
u32 carry_layers_now(const struct carry_engine *engine)
{
	struct mutex *lock = engine->variable[CARRY_virtax_mutex];
	void *layer;
	u32 count = 0;

	mutex_lock(lock);
	for (layer = carry_the(engine, Layer_all, void *); layer; layer = carry_pointer(layer, CARRY_LAYER_NEXT))
		count++;
	mutex_unlock(lock);
	return count;
}

/*
 * Nothing more leaves for the put-away file while a hand-over goes on.
 * virtax_host has a brake for that: after a write to the file that failed, it
 * puts nothing away for a second (Away.zig: failed_at, rest_ms). Here it is
 * told that one failed just now, over and over; what it knew before comes back
 * after (carry_let_leave), or goes to the new module.
 */
static void carry_hold_back(struct carry_work *work)
{
	u64 *failed_at = &carry_the(work->from, Away_failed_at, u64);

	/* Not what was said here last: one did fail, before all this or just now. */
	if (READ_ONCE(*failed_at) != work->told_failed_at)
		work->failed_at = READ_ONCE(*failed_at);
	work->told_failed_at = ktime_get_ns() / NSEC_PER_MSEC;
	smp_store_release(failed_at, work->told_failed_at);
}

/*
 * Has every fault that waits for room under the limit look again. It sleeps for
 * a second unless told, and the module does not tell it that the limit was
 * lifted, be it by the worker.
 */
static void carry_wake_writers(struct carry_engine *engine)
{
	atomic64_inc(engine->variable[CARRY_virtax_away_generation]);
	wake_up_all(engine->variable[CARRY_virtax_away_room_queue]);
}

/*
 * Takes the brake off, unless a write did fail meanwhile. Whoever waits for
 * room is told: it puts pages away itself, where the module's own thread
 * rests for half a second after what it took for a failed write.
 */
static void carry_let_leave(struct carry_work *work)
{
	cmpxchg(&carry_the(work->from, Away_failed_at, u64), work->told_failed_at, work->failed_at);
	carry_wake_writers(work->from);
}

/*
 * Waits for the pages on their way to the put-away file to be written and let
 * go of, and for the module's own thread to be back asleep. No other page
 * leaves meanwhile (carry_hold_back), so it lasts as long as the disk takes
 * for those: two batches of 4 MiB at the most. Calls wait; a tenth of a second
 * at first, and twice as long each time it is tried again. Machines may write
 * what they might have without a relief, and no more: the limit is lifted only
 * after (carry_lift_limit), so that a disk too slow for this costs them nothing
 * to pay for.
 */
static u32 carry_settle_ms = 100;

static int carry_settle(struct carry_work *work)
{
	struct carry_engine *from = work->from;
	unsigned long loop = carry_symbol(from->module, "virtax_away_loop");
	struct task_struct *thread = carry_the(from, virtax_away_thread, struct task_struct *);
	struct mutex *lock = from->variable[CARRY_virtax_mutex];
	u64 began = ktime_get_ns();
	bool still;
	int error;

	if (!loop)
		return carry_not(work, -ENOENT, "the put-away thread's loop is not found");
	do {
		if (ktime_get_ns() - began > (u64)carry_settle_ms * NSEC_PER_MSEC) {
			error = carry_not(work, -EAGAIN, "pages are still on their way to the put-away file after %u ms",
					  carry_settle_ms);
			carry_settle_ms = min(2 * carry_settle_ms, 5000);
			return error;
		}
		carry_hold_back(work);
		atomic_set(from->variable[CARRY_virtax_away_flushing], 1);
		wake_up(from->variable[CARRY_virtax_away_work_queue]);
		usleep_range(100, 300);
		mutex_lock(lock);
		still = !atomic_read(from->variable[CARRY_virtax_away_flushing]) &&
			!READ_ONCE(carry_the(from, Away_pending_len, u64)) &&
			!READ_ONCE(carry_the(from, Away_draining_len, u64)) &&
			!READ_ONCE(carry_the(from, Away_flushing, u64)) &&
			!READ_ONCE(carry_the(from, Away_drain_active, u8)) &&
			carry_keeps_none(from) && carry_sleeps_in(thread, from->module, loop);
		mutex_unlock(lock);
	} while (!still);
	work->told->settle_us = (ktime_get_ns() - began) / NSEC_PER_USEC;
	return 0;
}

/*
 * What machines may write while the limit is lifted before they are held up
 * again. They pay for it after: one that writes faster than the disk waits
 * until all it was let write is put away. So it is little; it may be given
 * again when a try fails, up to the most. Under the least it is not worth it.
 */
#define CARRY_SPARE_PAGES (SZ_16M >> PAGE_SHIFT)
#define CARRY_MOST_PAGES (SZ_64M >> PAGE_SHIFT)
#define CARRY_LEAST_PAGES (SZ_4M >> PAGE_SHIFT)

/*
 * Lifts the limit on memory for the end of a hand-over: nothing is put away
 * meanwhile, and a fault that waits for room under the limit would wait inside
 * the module. Never by more than the file has room for, or what is held
 * over the limit could not be put away after. `only_look` says whether it can
 * be, once what is on its way to the file is there.
 */
static int carry_lift_limit(struct carry_work *work, bool only_look)
{
	struct carry_engine *from = work->from;
	u64 used = READ_ONCE(carry_the(from, Away_used, u64)) + READ_ONCE(carry_the(from, Away_flushing, u64));
	u64 slots = carry_the(from, Away_slots, u64);
	u64 held = READ_ONCE(carry_the(from, virtax_held, u64));
	u64 highest = work->keep + (slots > used ? slots - used : 0);

	if (work->keep == CARRY_NO_LIMIT || held + CARRY_SPARE_PAGES <= work->keep)
		return 0;
	if (held + CARRY_LEAST_PAGES > highest)
		return carry_not(work, -EBUSY, "the machines hold all they may, and the put-away file is full");
	highest = min(highest, work->keep + CARRY_MOST_PAGES);
	if (held + CARRY_LEAST_PAGES > highest)
		return carry_not(work, -EAGAIN, "the machines hold more than they may, not put away yet");
	if (!only_look)
		smp_store_release(&carry_the(from, Away_keep, u64), min(held + CARRY_SPARE_PAGES, highest));
	return 0;
}

static void carry_kick(struct carry_engine *engine)
{
	atomic_set(engine->variable[CARRY_virtax_away_kicked], 1);
	wake_up(engine->variable[CARRY_virtax_away_work_queue]);
}

/*
 * Writes one region in the new shape. A field both shapes have goes to its
 * new place; the two only some releases have go by a rule of their own:
 *
 *   freezing  0, since no call is in the module.
 *   below     the pages the region may map from a layer under its own. A
 *             release without it unmaps such a page whenever anything maps
 *             it. Going to one that has it, every bit is set: nothing says
 *             which pages are mapped so, and a bit too many costs one
 *             unmapping more, where a bit missing would leave a machine
 *             reading, for good and with no error, a page it has since
 *             written. Going to one without it, it is left out.
 */
static int carry_reshape(struct carry_work *work, struct carry_reshaped *one, void *old)
{
	const struct carry_shape *was = work->from->shape, *is = work->to->shape;
	u64 words = carry_region(was, old, words, u64);
	u32 kinds = is->at[CARRY_REGION_below] >= 0 ? 3 : 2;
	int field;

	one->old = old;
	one->old_bits = carry_region(was, old, written, u64 *);
	one->bytes = 2 * words * sizeof(u64);
	one->new = kvzalloc(is->size, GFP_KERNEL);
	one->new_bits = kvcalloc(kinds * words, sizeof(u64), GFP_KERNEL);
	if (!one->new || !one->new_bits)
		return -ENOMEM;
	for (field = 0; field < CARRY_REGION_FIELD_COUNT; field++)
		if (was->at[field] >= 0 && is->at[field] >= 0)
			memcpy(one->new + is->at[field], old + was->at[field], carry_region_sizes[field]);
	carry_region(is, one->new, written, u64 *) = one->new_bits;
	carry_region(is, one->new, writable, u64 *) = one->new_bits + words;
	if (kinds == 3) {
		carry_region(is, one->new, below, u64 *) = one->new_bits + 2 * words;
		memset(one->new_bits + 2 * words, carry_gets_wrong(below) ? 0 : 0xff, words * sizeof(u64));
	}
	work->told->bitmap_bytes += one->bytes;
	return 0;
}

/* Writes every region anew, beside the old ones, with the links between them. */
static int carry_build(struct carry_work *work)
{
	const struct carry_shape *was = work->from->shape, *is = work->to->shape;
	struct carry_handover *told = work->told;
	u64 began = ktime_get_ns();
	void *region, *memory;
	DEFINE_XARRAY(places);
	int error = 0;
	u32 at;

	work->first_region = carry_the(work->from, Region_all, void *);
	if (was == is)
		return 0;
	work->regions = kvcalloc(told->regions + 1, sizeof(*work->regions), GFP_KERNEL);
	work->heads = kvcalloc(told->memories + 1, sizeof(*work->heads), GFP_KERNEL);
	if (!work->regions || !work->heads)
		return -ENOMEM;
	for (region = work->first_region; region && !error; region = carry_region(was, region, next, void *)) {
		struct carry_reshaped *one = &work->regions[work->region_count++];

		error = carry_reshape(work, one, region);
		if (!error)
			error = xa_err(xa_store(&places, (unsigned long)region, one->new, GFP_KERNEL));
	}
	for (at = 0; at < work->region_count && !error; at++) {
		void *new = work->regions[at].new;
		void *next = carry_region(is, new, next, void *), *sibling = carry_region(is, new, sibling, void *);

		carry_region(is, new, next, void *) = next ? xa_load(&places, (unsigned long)next) : NULL;
		carry_region(is, new, sibling, void *) = sibling ? xa_load(&places, (unsigned long)sibling) : NULL;
		if ((next && !carry_region(is, new, next, void *)) ||
		    (sibling && !carry_region(is, new, sibling, void *)))
			error = -EUCLEAN;
	}
	for (memory = carry_the(work->from, Memory_all, void *); memory && !error;
	     memory = carry_pointer(memory, CARRY_MEMORY_NEXT)) {
		region = carry_pointer(memory, CARRY_MEMORY_REGIONS);
		if (!region)
			continue;
		work->heads[work->head_count].memory = memory;
		work->heads[work->head_count].regions = xa_load(&places, (unsigned long)region);
		if (!work->heads[work->head_count++].regions)
			error = -EUCLEAN;
	}
	if (!error && work->first_region)
		work->first_region = xa_load(&places, (unsigned long)work->first_region);
	xa_destroy(&places);
	told->reshaped = work->region_count;
	told->build_us = (ktime_get_ns() - began) / NSEC_PER_USEC;
	return error ? carry_not(work, error, "the regions cannot be written anew") : 0;
}

/*
 * The last step: both gates are closed with nobody inside, and nothing here
 * can fail. From the last line on, the machines are the new module's.
 */
static void carry_change_hands(struct carry_work *work)
{
	struct carry_engine *from = work->from, *to = work->to;
	int which;
	u32 at;

	for (at = 0; at < work->region_count && !carry_gets_wrong(written); at++)
		memcpy(work->regions[at].new_bits, work->regions[at].old_bits, work->regions[at].bytes);
	for (at = 0; at < work->head_count; at++)
		*(void **)(work->heads[at].memory + CARRY_MEMORY_REGIONS) = work->heads[at].regions;
	for (which = 0; which < CARRY_VARIABLE_COUNT; which++) {
		if (!carry_moved_sizes[which])
			continue;
		memcpy(to->variable[which], from->variable[which], carry_moved_sizes[which]);
		memset(from->variable[which], 0, carry_moved_sizes[which]);
	}
	carry_the(to, Memory_all, void *) = carry_the(from, Memory_all, void *);
	carry_the(from, Memory_all, void *) = NULL;
	carry_the(to, Region_all, void *) = work->first_region;
	carry_the(from, Region_all, void *) = NULL;
	if (carry_gets_wrong(held))
		carry_the(to, virtax_held, u64)++;
	/* The limit the old module had before it was lifted; the old one, which holds nothing now, has none. */
	carry_the(to, Away_keep, u64) = work->keep;
	carry_the(from, Away_keep, u64) = CARRY_NO_LIMIT;
	/* And what it knew of failed writes. */
	if (carry_the(to, Away_failed_at, u64) == work->told_failed_at)
		carry_the(to, Away_failed_at, u64) = work->failed_at;
	/* A page written as zeros is known by being this very page: the pages change places. */
	if (!carry_gets_wrong(zero))
		swap(carry_the(to, virtax_zero, struct page *), carry_the(from, virtax_zero, struct page *));
	/* Counts that must only grow: a name or a writing given twice would be taken for the first. */
	carry_the(to, names_made, u64) = max(carry_the(to, names_made, u64), carry_the(from, names_made, u64));
	carry_the(to, virtax_writing, s64) = max(carry_the(to, virtax_writing, s64),
						 carry_the(from, virtax_writing, s64));
	smp_store_release(&carry_behind, to);
}

/*
 * A memory's inode says which mount it is of, and the old module takes its
 * mount down as it goes. Machines run meanwhile: both mounts are there and
 * behave alike.
 */
static void carry_change_mount(struct carry_work *work)
{
	struct mutex *lock = work->to->variable[CARRY_virtax_mutex];
	struct super_block *super = carry_super(work->to);
	void *memory;

	mutex_lock(lock);
	for (memory = carry_the(work->to, Memory_all, void *); memory;
	     memory = carry_pointer(memory, CARRY_MEMORY_NEXT))
		WRITE_ONCE(((struct inode *)carry_pointer(memory, CARRY_MEMORY_INODE))->i_sb, super);
	mutex_unlock(lock);
}

/* Lets go of the structures not in use: the old ones once done, the new ones when not. */
static void carry_let_go(struct carry_work *work, bool done)
{
	u32 at;

	for (at = 0; at < work->region_count; at++) {
		kvfree(done ? work->regions[at].old : work->regions[at].new);
		kvfree(done ? work->regions[at].old_bits : work->regions[at].new_bits);
	}
	kvfree(work->regions);
	kvfree(work->heads);
}

/* How long machines may be held up for the faults inside to end, try after try: short first. */
static const u32 carry_patience_us[] = { 100, 100, 200, 200, 500, 500, 1000, 1000, 2000, 2000, 5000, 5000,
					 10000, 10000, 20000, 20000, 50000, 100000 };

static bool carry_close_faults(struct carry_work *work, u32 patience_us)
{
	u64 began = ktime_get_ns();

	work->told->faults_tries++;
	if (carry_close(&carry_faults, patience_us))
		return true;
	work->told->faults_vain_ns = max(work->told->faults_vain_ns, ktime_get_ns() - began);
	work->in_the_way = true;
	return false;
}

/*
 * The same for calls. One may last seconds (a merge that reads its layers
 * back from the file) and every other call of the worker's waits outside
 * while the gate is closed on it. So it is closed at a moment without a call,
 * and only when there is none for a fifth of a second does it close on the
 * calls inside, for a tenth of a second at the most.
 */
static bool carry_close_calls(struct carry_work *work, u32 most_ms)
{
	u64 until = ktime_get_ns() + (u64)most_ms * NSEC_PER_MSEC;
	u32 patience_ms = 5;

	for (;;) {
		work->told->calls_tries++;
		if (carry_close_empty(&carry_calls, 200 * USEC_PER_MSEC) ||
		    carry_close(&carry_calls, patience_ms * USEC_PER_MSEC))
			return true;
		if (ktime_get_ns() >= until)
			return false;
		patience_ms = min(2 * patience_ms, 100);
	}
}

/* virtax_host's put_away call (c/abi.h), by which a worker orders where memory over a limit goes. */
struct carry_order {
	char into[PATH_MAX];
	u64 keep, keeping, room;
	u32 failure, reserved;
};
#define CARRY_PUT_AWAY _IOWR('x', 11, struct carry_order)

/*
 * Gives the new module the put-away order it goes on with, as a worker would.
 * It changes nothing when the module takes it. A release may be stricter than
 * the one before, and then says so here, before the worker gets to it. `order`
 * is memory of the program that asked for all this: a call reads its argument
 * from there.
 */
static int carry_ask(struct carry_work *work, struct carry_order __user *order)
{
	struct carry_engine *to = work->to;
	struct carry_order *said;
	long answer;

	if (!*(char *)to->variable[CARRY_Away_path] && work->keep == CARRY_NO_LIMIT)
		return 0;
	said = kvzalloc(sizeof(*said), GFP_KERNEL);
	if (!said)
		return carry_not(work, -ENOMEM, "no memory for the put-away order");
	strscpy(said->into, to->variable[CARRY_Away_path], sizeof(said->into));
	said->keep = work->keep == CARRY_NO_LIMIT ? CARRY_NO_LIMIT : work->keep << PAGE_SHIFT;
	answer = copy_to_user(order, said, sizeof(*said)) ? -EFAULT :
		 to->files[CARRY_CONTROL]->unlocked_ioctl(NULL, CARRY_PUT_AWAY, (unsigned long)order);
	if (!answer && get_user(said->failure, &order->failure))
		answer = -EFAULT;
	if (answer || said->failure)
		answer = carry_not(work, -EPROTO, "%s does not take this put-away order (failure %u, %ld): a keep of %llu pages",
				   to->module->version, said->failure, answer, work->keep);
	kvfree(said);
	return answer;
}

/* One try at it, waiting `patience_us` at most for the machines' touches to end. */
static int carry_pass_once(struct carry_work *work, u32 fail_at, u32 patience_us)
{
	struct carry_engine *from = work->from, *to = work->to;
	struct mutex *from_lock = from->variable[CARRY_virtax_mutex], *to_lock = to->variable[CARRY_virtax_mutex];
	struct carry_handover *told = work->told;
	bool done = false;
	int error;

	work->in_the_way = false;
	work->region_count = work->head_count = 0;
	work->regions = NULL;
	work->heads = NULL;
	told->memories = told->regions = told->layers = told->reshaped = 0;
	told->bitmap_bytes = 0;
	error = fail_at == 1 ? carry_not(work, -EIO, "stopped on purpose at step 1") : carry_settle(work);
	if (!error)
		error = carry_lift_limit(work, false);
	if (error)
		goto out;
	carry_wake_writers(from);

	mutex_lock(from_lock);
	mutex_lock_nested(to_lock, SINGLE_DEPTH_NESTING);
	error = fail_at == 2 ? carry_not(work, -EIO, "stopped on purpose at step 2") : carry_sound(work);
	if (!error)
		error = fail_at == 3 ? carry_not(work, -EIO, "stopped on purpose at step 3") : carry_build(work);
	if (error)
		goto unlock;
	if (fail_at == 4 || !carry_close_faults(work, patience_us)) {
		error = carry_not(work, -EAGAIN, fail_at == 4 ? "stopped on purpose at step 4" :
								"a machine's touch of its memory does not end");
		goto unlock;
	}
	if (fail_at == 5 || !carry_all_zero(from, carry_empty_sizes)) {
		told->faults_shut_ns = carry_open(&carry_faults);
		error = carry_not(work, -EAGAIN, fail_at == 5 ? "stopped on purpose at step 5" :
								"the module is not still");
		goto unlock;
	}
	told->pages_held = carry_the(from, virtax_held, u64);
	told->pages_away = carry_the(from, Away_used, u64);
	carry_change_hands(work);
	told->faults_shut_ns = carry_open(&carry_faults);
	done = true;
unlock:
	mutex_unlock(to_lock);
	mutex_unlock(from_lock);
out:
	if (done)
		carry_change_mount(work);
	carry_let_go(work, done);
	return error;
}

/*
 * From one module to the other, with the calls' gate closed. `fail_at` stops
 * it on purpose, at each step in turn. A machine's touch that does not end
 * may be waiting for the module's own lock, or for room under the limit:
 * between two tries it has the lock, and the limit is lifted anew.
 */
static int carry_pass(struct carry_work *work, u32 fail_at)
{
	struct mutex *lock = work->from->variable[CARRY_virtax_mutex];
	int error, at;

	work->keep = carry_the(work->from, Away_keep, u64);
	/* Looked at before anything is held back: to hold more than they may, machines need the file most. */
	error = carry_lift_limit(work, true);
	if (error)
		return error;
	carry_hold_back(work);
	/* Whoever puts a page away looks at that under this lock: from here on, nobody does. */
	mutex_lock(lock);
	mutex_unlock(lock);
	for (at = 0; at < ARRAY_SIZE(carry_patience_us); at++) {
		error = carry_pass_once(work, fail_at, carry_patience_us[at]);
		if (!error || !work->in_the_way)
			break;
		usleep_range(200, 1000);
	}
	if (error) {
		smp_store_release(&carry_the(work->from, Away_keep, u64), work->keep);
		carry_let_leave(work);
	}
	carry_kick(error ? work->from : work->to);
	return error;
}

/*
 * Hands everything over from the module behind to another that holds nothing.
 * Whatever stops it leaves the machines with the module they had, as they
 * were, but for one case that is said (`stuck`): the new module refused the
 * put-away order, and the way back was barred as well.
 */
int carry_hand_over(struct carry_engine *from, struct carry_engine *to, u32 calls_ms, u32 fail_at,
		    void __user *order, struct carry_handover *told, char *why, int room)
{
	struct carry_work work = { .from = from, .to = to, .told = told, .why = why, .room = room };
	int error, again;

	memset(told, 0, sizeof(*told));
	if (!carry_holds_nothing(to))
		return carry_not(&work, -EBUSY, "the module to take over holds something");
	if (!carry_close_calls(&work, calls_ms))
		return carry_not(&work, -EAGAIN, "a call to the module has not ended within %u ms", calls_ms);
	error = carry_pass(&work, fail_at);
	if (!error && order && carry_ask(&work, order)) {
		error = -EPROTO;
		told->stuck = true;
		for (again = 0; again < 10 && told->stuck; again++) {
			struct carry_handover unsaid = {};
			char unheard[64];
			struct carry_work back = { .from = to, .to = from, .told = &unsaid,
						   .why = unheard, .room = sizeof(unheard) };

			told->stuck = carry_pass(&back, 0) != 0;
		}
	}
	told->calls_shut_us = carry_open(&carry_calls) / NSEC_PER_USEC;
	return error;
}
