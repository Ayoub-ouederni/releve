#!/bin/bash
# limit.py's case of a put-away file that fills up while a relief waits for the
# pages on their way to it, with that file on a disk whose writes take MS more
# milliseconds (the kernel's dm-delay, over a file in /var/tmp). As root.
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
truncate -s 1G "$at/image" && mkdir "$at/disk" && loop=$(losetup -f --show "$at/image") && mkfs.ext4 -q -F "$loop" &&
	dmsetup create "$name" --table "0 $(blockdev --getsz "$loop") delay $loop 0 0 $loop 0 $1" &&
	mount "/dev/mapper/$name" "$at/disk" || exit 1
echo "writes take $1 ms more:"
python3 tests/limit.py "$at/disk" "$2" "$3" filling
