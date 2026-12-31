#!/bin/bash
# `releve swap` killed outright at any moment, then `releve recover`: the
# machines must have one module or the other, whole, under its own name, with
# the relay gone.   usage: killed.sh ONE.ko OTHER.ko [TIMES]
cd "$(dirname "$0")/.." || exit 1
one=$1 other=$2 bad=0 forward=0 back=0 untouched=0
for ((at = 0; at < ${3:-30}; at++)); do
	was=$(cat /sys/module/virtax_host/version)
	if [ "$was" = "$(modinfo -F version "$one")" ]; then to=$other; else to=$one; fi
	./releve swap "$to" >/dev/null 2>&1 &
	sleep "0.$(printf %03d $((RANDOM % 700)))"
	kill -KILL $! 2>/dev/null
	wait $! 2>/dev/null
	# A step the kernel was in goes on to its end; the relay takes one command at a time.
	for ((again = 0; again < 20; again++)); do said=$(./releve recover 2>&1) && break; sleep 0.2; done
	now=$(cat /sys/module/virtax_host/version 2>/dev/null)
	nodes=$(ls /dev/virtax-* | tr '\n' ' ') right=1
	[ "$nodes" = "/dev/virtax-control /dev/virtax-memory /dev/virtax-storage " ] || right=0
	for name in control memory storage; do
		[ "$(stat -c '%Hr:%Lr' /dev/virtax-$name)" = "$(cat /sys/class/misc/virtax-$name/dev)" ] || right=0
	done
	[ "$(lsmod | grep -c '^virtax')" = 1 ] && ./releve status >/dev/null || right=0
	if [ $right = 0 ]; then bad=$((bad + 1)); echo "WRONG after a kill on the way from $was: $said; now $now; $nodes; $(lsmod | grep '^virtax' | tr '\n' ' ')"; break
	elif grep -q "no relief" <<<"$said"; then untouched=$((untouched + 1))
	elif [ "$now" = "$was" ]; then back=$((back + 1)); else forward=$((forward + 1)); fi
done
echo "$at kills: $forward ended forward, $back went back, $untouched were before the first step or after the last; $bad wrong"
[ $bad = 0 ]
