#!/usr/bin/env python3
"""Reads the layout of the module's state out of a release's own source.

A release's DKMS package carries host.c, the C its Zig is written out as. This
script reads the structures and the global variables the state lives in from
that file, works out each field's offset by C's rules, and checks the result
against the sizeof the file itself asserts (the compiler checks that same
assertion when the module is built). Nothing is taken from memory or from a
table written by hand: a field this script does not understand is an error.

usage: extract.py HOST_C [--json]
"""
import json
import re
import sys

STRUCTS = ("Memory", "Region", "Layer", "Chain", "Away_Entry")
SCALARS = {"uint64_t": 8, "uintptr_t": 8, "int64_t": 8, "uint32_t": 4, "int32_t": 4,
           "signed int": 4, "uint16_t": 2, "uint8_t": 1, "bool": 1}


def sizes(text):
    """The sizeof and alignment host.c asserts for each of its structures."""
    found = {}
    for name, size, again, align in re.findall(
            r"zig_static_assert\(sizeof\(struct (\w+)\) == (\d+) && zig_alignOf\(struct (\w+)\) == (\d+)", text):
        assert name == again
        found[name] = (int(size), int(align))
    # A structure whose alignment is one byte asserts its size alone.
    for name, size in re.findall(r"zig_static_assert\(sizeof\(struct (\w+)\) == (\d+)[, ]", text):
        found.setdefault(name, (int(size), 1))
    return found


def typedefs(text):
    return dict((name, SCALARS[base]) for base, name in
                re.findall(r"^typedef (uint\d+_t) (enum__\w+);", text, re.M))


def arrays(text):
    """`struct arr_N_T { T array[N]; }`: size and alignment."""
    return {name: (kind.strip(), int(count)) for name, kind, count in
            re.findall(r"^struct (arr_\w+) \{ ([^;]*?)\s*array\[(\d+)\](?: \w+)?; \};", text, re.M)}


def measure(kind, text_sizes, enums, arrs):
    kind = kind.strip()
    if kind.endswith("*"):
        return 8, 8
    if kind in SCALARS:
        return SCALARS[kind], SCALARS[kind]
    if kind in enums:
        return enums[kind], enums[kind]
    if kind.startswith("struct "):
        name = kind[len("struct "):]
        if name in text_sizes:
            return text_sizes[name]
        if name in arrs:
            inner, count = arrs[name]
            size, align = measure(inner, text_sizes, enums, arrs)
            return size * count, align
    raise SystemExit(f"extract: the size of {kind!r} is not known")


def layout(text):
    known, enums, arrs = sizes(text), typedefs(text), arrays(text)
    out = {}
    for full, body in re.findall(r"^struct (\w+) \{\n(.*?)^\};", text, re.M | re.S):
        plain = re.sub(r"_\d+$", "", full)
        if plain not in STRUCTS:
            continue
        if plain in out:
            raise SystemExit(f"extract: two structures are named {plain}")
        at, fields, most = 0, {}, 1
        for line in body.splitlines():
            parsed = re.match(r"^ (.*?)(\w+)(?: zig_nonstring)?;$", line)
            if not parsed:
                raise SystemExit(f"extract: cannot read {full}: {line!r}")
            size, align = measure(parsed[1], known, enums, arrs)
            at = (at + align - 1) // align * align
            fields[parsed[2]] = [at, size]
            at, most = at + size, max(most, align)
        at = (at + most - 1) // most * most
        if known.get(full, (None,))[0] != at:
            raise SystemExit(f"extract: {full} comes to {at} bytes, the source asserts {known.get(full)}")
        out[plain] = {"size": at, "fields": fields}
    missing = [name for name in STRUCTS if name not in out]
    if missing:
        raise SystemExit(f"extract: no structure named {missing}")
    variables = {}
    for kind, name in re.findall(
            r"^static ((?:struct \w+ |void |uint64_t |uint32_t |signed int |bool |uint8_t )\**)"
            r"((?:Memory|Region|Layer|Away|names)_\w+__\d+);", text, re.M):
        plain = re.sub(r"__\d+$", "", name)
        if plain in variables:
            raise SystemExit(f"extract: two variables are named {plain}")
        variables[plain] = measure(kind, known, enums, arrs)[0]
    return {"structs": out, "variables": variables}


if __name__ == "__main__":
    found = layout(open(sys.argv[1]).read())
    if "--json" in sys.argv:
        print(json.dumps(found))
    else:
        for name, one in found["structs"].items():
            print(f"{name} {one['size']}: " + " ".join(f"{f}@{o}+{s}" for f, (o, s) in one["fields"].items()))
        print("variables: " + " ".join(f"{n}:{s}" for n, s in sorted(found["variables"].items())))
