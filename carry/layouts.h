/* SPDX-License-Identifier: GPL-2.0 */
/* Written by layouts/make.py from the releases' own sources. Not edited by hand. */
#ifndef VIRTAX_CARRY_LAYOUTS_H
#define VIRTAX_CARRY_LAYOUTS_H

/* Every field a Region has or had: its name and size. */
#define CARRY_REGION_FIELDS(field) \
	field(pages, 8) \
	field(chain, 8) \
	field(written, 8) \
	field(writable, 8) \
	field(words, 8) \
	field(table, 8) \
	field(memory, 8) \
	field(at, 8) \
	field(next, 8) \
	field(sibling, 8) \
	field(pins, 4) \
	field(listing, 4) \
	field(writing, 4) \
	field(name, 64) \
	field(below, 8) \
	field(freezing, 4)

/* The same in every release below. */
#define CARRY_MEMORY_SIZE 112
#define CARRY_MEMORY_INODE 0
#define CARRY_MEMORY_PAGES 8
#define CARRY_MEMORY_REGIONS 16
#define CARRY_MEMORY_NEXT 24
#define CARRY_MEMORY_TAKERS 32
#define CARRY_MEMORY_LAYING 40
#define CARRY_LAYER_SIZE 136
#define CARRY_LAYER_STORE 0
#define CARRY_LAYER_FILE 8
#define CARRY_LAYER_PAGES 16
#define CARRY_LAYER_NEXT 32
#define CARRY_LAYER_REFS 60
#define CARRY_LAYER_MERGING 52
#define CARRY_LAYER_LISTED 131
#define CARRY_LAYER_FILLING 130
#define CARRY_CHAIN_SIZE 520
#define CARRY_CHAIN_LAYERS 0
#define CARRY_CHAIN_DEPTH 512
#define CARRY_CHAIN_MOST 64

/* A Region's shapes: its size, and where each field is, -1 for one it does not have. */
#define CARRY_SHAPES \
	{ 160, { 0, 8, 16, 24, 32, 40, 48, 56, 64, 72, 80, 84, 88, 92, -1, -1 } }, \
	{ 168, { 0, 8, 16, 24, 40, 48, 56, 64, 72, 80, 88, 92, 100, 104, 32, 96 } },

/* The releases known, and the shape each has. */
#define CARRY_RELEASES \
	{ "0.1.22", 0 }, \
	{ "0.1.24", 1 }, \
	{ "0.1.25", 1 }, \
	{ "0.1.26", 1 }, \
	{ "0.1.27", 1 }, \
	{ "0.1.28", 1 }, \
	{ "0.1.29", 1 }, \
	{ "0.1.30", 1 },

#endif
