#!/bin/bash
# Are the tests blind? Builds a relay that gets one thing wrong on purpose, and
# asks tests/carried.py to look: it must see each of the four, and nothing
# wrong with the same relay told to get nothing wrong.
#
# Two of them leave the module's count of memory wrong for good: for a machine
# to throw away, never a host. Restart it after.   usage: blind.sh 0.1.22.ko 0.1.28.ko
cd "$(dirname "$0")/.." || exit 1
old=$1 new=$2 blind=0
[ "$(modinfo -F version "$old")" = 0.1.22 ] || { echo "the first must be 0.1.22: its regions are written anew"; exit 2; }
relay=$(mktemp -d) && cp carry/*.[ch] carry/Kbuild carry/Makefile "$relay" && make -C "$relay" CARRY_TESTS=y modules >"$relay/log" 2>&1 ||
	{ tail "$relay/log"; exit 2; }
at=0
for what in nothing below written held zero; do
	number=$(modinfo -F parm "$relay/virtax_carry.ko" | grep -oE "[0-9] $what" | cut -d' ' -f1)
	[ "$(cat /sys/module/virtax_host/version)" = 0.1.22 ] || ./releve swap "$old" >/dev/null || exit 2
	said=$(tests/carried.py "$new" "$relay/virtax_carry.ko" "wrong=${number:-0}" 2>&1); failed=$?
	seen=$(grep '^WRONG' <<<"$said" | cut -c7- | tr '\n' ';')
	if [ $what = nothing ]; then
		[ $failed = 0 ] && echo "ok    nothing wrong, nothing seen" || { echo "WRONG $said"; blind=1; }
	elif [ $failed = 1 ] && [ -n "$seen" ]; then echo "ok    $what got wrong on purpose, seen: $seen"
	else echo "BLIND $what got wrong on purpose and nothing seen: $said"; blind=1; fi
done
rm -r "$relay"
exit $blind
