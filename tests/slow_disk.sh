#!/bin/bash
# limit.py's three cases where the disk's speed matters, with the put-away file on
# one whose writes take MS more milliseconds (the kernel's dm-delay, over a file
# in /var/tmp): reliefs while memory pours into the file, as it fills up, and with
# far more in memory than the limit. A relief must wait for the pages on their way
# to the disk, and for no others; and where the disk is too slow for its first
# try, that must cost the machines no more than the disk does.
# As root.
#   usage: slow_disk.sh MS A.ko B.ko
cd "$(dirname "$0")/.." || exit 1
modprobe dm-delay || { echo "this takes the kernel's dm-delay"; exit 1; }
at=$(mktemp -d /var/tmp/releve-slow.XXXX) name=releve-slow-$$ loop=
undo() {
	umount "$at/disk" 2>/dev/null
	dmsetup remove "$name" 2>/dev/null
	[ -n "$loop" ] && losetup -d "$loop"
	rm -rf --one-file-system "$at"
}
trap undo EXIT
truncate -s 1200M "$at/image" && mkdir "$at/disk" && loop=$(losetup -f --show "$at/image") && mkfs.ext4 -q -F "$loop" &&
	dmsetup create "$name" --table "0 $(blockdev --getsz "$loop") delay $loop 0 0 $loop 0 $1" &&
	mount "/dev/mapper/$name" "$at/disk" || exit 1
echo "writes take $1 ms more:"
python3 tests/limit.py "$at/disk" "$2" "$3" slow
