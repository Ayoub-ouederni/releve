#!/usr/bin/env python3
"""Writes carry/layouts.h: what each release's state looks like in memory.

Reads the host.c of each release's official DKMS package, for both
processors, with extract.py. Two releases whose structures are alike share a
shape. A difference between processors, or in a structure the hand-over does
not convert, stops it here rather than on a host.

usage: make.py DIRECTORY > ../carry/layouts.h
DIRECTORY holds one directory a release, named by its version, with the
package's files under it.
"""
import glob
import os
import sys

from extract import layout

USED = {
    "Memory": "inode pages regions next takers laying".split(),
    "Layer": "store file pages next refs merging listed filling".split(),
    "Chain": "layers depth".split(),
}


def read(root):
    releases = []
    for path in sorted(os.listdir(root), key=lambda v: [int(x) for x in v.split(".")]):
        arm = glob.glob(f"{root}/{path}/**/arm64/host.c", recursive=True)
        x86 = [p for p in glob.glob(f"{root}/{path}/**/host.c", recursive=True) if "/arm64/" not in p]
        if len(arm) != 1 or len(x86) != 1:
            raise SystemExit(f"make: {path}: expected one host.c a processor, found {arm + x86}")
        shapes = [layout(open(p).read()) for p in (arm[0], x86[0])]
        if shapes[0] != shapes[1]:
            raise SystemExit(f"make: {path}: the two processors' layouts differ")
        releases.append((path, shapes[0]))
    return releases


def main():
    releases = read(sys.argv[1])
    region_fields, size_of = [], {}
    for _, found in releases:
        for field, (_, size) in found["structs"]["Region"]["fields"].items():
            if field not in region_fields:
                region_fields.append(field)
            if size_of.setdefault(field, size) != size:
                raise SystemExit(f"make: Region.{field} changes size between releases")
        for name in ("Memory", "Layer", "Chain", "Away_Entry"):
            if found["structs"][name] != releases[0][1]["structs"][name]:
                raise SystemExit(f"make: {name} changes between releases; only Region is converted")
    shapes, of_release = [], {}
    for version, found in releases:
        region = found["structs"]["Region"]
        if region not in shapes:
            shapes.append(region)
        of_release[version] = shapes.index(region)

    out = ["/* SPDX-License-Identifier: GPL-2.0 */",
           "/* Written by layouts/make.py from the releases' own sources. Not edited by hand. */",
           "#ifndef VIRTAX_CARRY_LAYOUTS_H", "#define VIRTAX_CARRY_LAYOUTS_H", ""]
    out.append("/* Every field a Region has or had: its name and size. */")
    out.append("#define CARRY_REGION_FIELDS(field) \\")
    out += [f"\tfield({name}, {size_of[name]}) \\" for name in region_fields[:-1]]
    out.append(f"\tfield({region_fields[-1]}, {size_of[region_fields[-1]]})")
    out.append("")
    first = releases[0][1]["structs"]
    out.append("/* The same in every release below. */")
    for name, fields in USED.items():
        out.append(f"#define CARRY_{name.upper()}_SIZE {first[name]['size']}")
        for field in fields:
            out.append(f"#define CARRY_{name.upper()}_{field.upper()} {first[name]['fields'][field][0]}")
    out.append(f"#define CARRY_CHAIN_MOST {first['Chain']['fields']['layers'][1] // 8}")
    out.append("")
    out.append("/* A Region's shapes: its size, and where each field is, -1 for one it does not have. */")
    out.append("#define CARRY_SHAPES \\")
    for at, shape in enumerate(shapes):
        places = ", ".join(str(shape["fields"].get(f, [-1])[0]) for f in region_fields)
        out.append(f"\t{{ {shape['size']}, {{ {places} }} }}," + (" \\" if at < len(shapes) - 1 else ""))
    out.append("")
    out.append("/* The releases known, and the shape each has. */")
    out.append("#define CARRY_RELEASES \\")
    listed = list(of_release.items())
    for at, (version, shape) in enumerate(listed):
        out.append(f"\t{{ \"{version}\", {shape} }}," + (" \\" if at < len(listed) - 1 else ""))
    out += ["", "#endif"]
    print("\n".join(out))


main()
