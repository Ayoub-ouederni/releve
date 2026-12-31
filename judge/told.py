# SPDX-License-Identifier: GPL-2.0
"""Reads a witness's file (judge/witness.c, struct told)."""
import struct

HEAD = struct.Struct("<12Q")
NAMES = ("magic steps still_laps still_bad ring_laps ring_bad first_bad_page first_bad_step first_bad_kind "
         "started now holds").split()
HOLDS, LENGTHS, MAGIC = 32768, 256, 0x73736E74697721


def read(raw):
    told = dict(zip(NAMES, HEAD.unpack_from(raw)))
    if told["magic"] != MAGIC:
        raise ValueError("no witness there yet")
    count = min(told["holds"], HOLDS)
    pairs = struct.unpack_from(f"<{2 * count}Q", raw, HEAD.size)
    told["hold"] = sorted(zip(pairs[::2], pairs[1::2]))
    told["lengths"] = list(struct.unpack_from(f"<{LENGTHS}Q", raw, HEAD.size + 16 * HOLDS))
    return told


def shortest(at):
    """The shortest hold counted in lengths[at], in ns."""
    return (8 + at % 8) << (at // 8 + 7)
