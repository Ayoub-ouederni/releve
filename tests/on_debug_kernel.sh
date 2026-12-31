#!/bin/bash
# Runs as root in a throwaway machine whose kernel checks every memory access
# (KASAN), every sleep and every page: the hops, the refusals and the kills,
# and then what that kernel had to say. .github/workflows/debug-kernel.yml
cd "$(dirname "$0")/.." || exit 1
bad=0
part() { echo "== $1"; shift; "$@" || { bad=1; echo "== FAILED: $*"; }; }
mount -t debugfs debug /sys/kernel/debug 2>/dev/null
dmesg -C
insmod modules/0.1.27/virtax_host.ko || exit 1
first=modules/0.1.22/virtax_host.ko last=modules/0.1.29/virtax_host.ko
part "hops" tests/hops.sh $first modules/0.1.24/virtax_host.ko $last
part "refusals" tests/refusals.sh $first $last
part "kills" tests/killed.sh $first $last 25
if [ -e /sys/kernel/debug/kmemleak ]; then
	echo scan >/sys/kernel/debug/kmemleak; sleep 6; echo scan >/sys/kernel/debug/kmemleak
	echo "== memory nobody points at any more: $(grep -c '^unreferenced' /sys/kernel/debug/kmemleak)"
	head -60 /sys/kernel/debug/kmemleak
fi
said=$(dmesg | grep -E 'BUG|WARNING|KASAN|Oops|sleeping function|possible .* locking|non-static key|Call Trace|general protection' | sort | uniq -c)
echo "== what the kernel said: ${said:-nothing}"
[ -z "$said" ] || { bad=1; dmesg | grep -vE 'loading out-of-tree|module verification' | tail -150; }
echo "== taint $(cat /proc/sys/kernel/tainted)"
[ $bad = 0 ] && echo "== everything held"
exit $bad
