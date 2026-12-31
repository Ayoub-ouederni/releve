#!/bin/bash
# From each release of virtax_host to each other one, looked at page by page (carried.py).
#   usage: hops.sh [MODULE.ko...]     all of modules/ unless given
cd "$(dirname "$0")/.." || exit 1
[ $# -gt 0 ] || set -- modules/*/virtax_host.ko
bad=0 hops=0
for from in "$@"; do
	for to in "$@"; do
		[ "$from" != "$to" ] || continue
		[ "$(cat /sys/module/virtax_host/version)" = "$(modinfo -F version "$from")" ] ||
			./releve swap "$from" >/dev/null || exit 1
		hops=$((hops + 1))
		if said=$(tests/carried.py "$to" 2>&1); then echo "ok   $(head -1 <<<"$said")"
		else echo "WRONG $said"; bad=$((bad + 1)); fi
	done
done
echo "$hops hops, $bad wrong"
[ $bad = 0 ]
