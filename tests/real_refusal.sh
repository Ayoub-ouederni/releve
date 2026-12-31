#!/bin/bash
# A refusal nobody staged. 0.1.27 takes a put-away limit of one page, under
# which no machine can go on (upstream ticket #3071); 0.1.28 refuses it. So a
# host left so cannot be handed to 0.1.28: the new module says no once it has
# the machines, and they go back to 0.1.27, which has them as before.
#   usage: real_refusal.sh 0.1.27.ko 0.1.28.ko FILE KEEP_MIB
cd "$(dirname "$0")/.." || exit 1
[ "$(cat /sys/module/virtax_host/version)" = "$(modinfo -F version "$1")" ] || ./releve swap "$1" >/dev/null || exit 1
tests/order.py "$3" 1p >/dev/null
out=$(./releve swap "$2" 2>&1); echo "$out" | sed 's/^/      /'
still=$(cat /sys/module/virtax_host/version)
tests/order.py "$3" "$4"
if [ "$still" = 0.1.27 ] && grep -q "does not take this put-away order (failure 12," <<<"$out" && ! lsmod | grep -q "virtax_carry\|virtax_host_old"; then
	echo "ok    the new module refused the state and 0.1.27 has the machines again"
else echo "WRONG the module is $still"; exit 1; fi
