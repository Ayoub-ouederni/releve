#!/bin/bash
# A server with processors to spare: a task that has one to itself is never
# seen off it, and must be looked at while it runs. Here everything but one
# spinning task is kept off the last processor, and reliefs must go as quickly
# as ever, with the task in its own code, in the kernel, and in a guest.
#
# The one in the kernel does nothing but system calls that take long and never
# sleep. The proof begins with the kernel's own wait for such tasks to come out
# (synchronize_rcu_tasks), which may take tens of seconds then, for a relief as
# for anything else that waits so. It is told apart, and not held against it.
#   usage: busy.sh A.ko B.ko [RELAY.ko]    RELAY.ko: one built with CARRY_TESTS=y,
#          to try the way taken when an interrupt does not see where a task is
cd "$(dirname "$0")/.." || exit 1
a=$1 b=$2 relay=$3 bad=0 last=$(($(nproc) - 1))
[ "$last" -gt 0 ] || { echo "this takes two processors"; exit 1; }
gcc -O1 -o tests/spin tests/spin.c || exit 1
one() { # MODULE [WRONG]
	taskset -c "0-$((last - 1))" python3 - "$1" ${2:+"$2" "wrong=$3"} <<'P'
import importlib.machinery, importlib.util, sys
loader = importlib.machinery.SourceFileLoader("releve", "./releve")
releve = importlib.util.module_from_spec(importlib.util.spec_from_loader("releve", loader))
sys.dont_write_bytecode = True
loader.exec_module(releve)
try:
    told = releve.swap(sys.argv[1], say=lambda text: None, tries=3, **({"relay": sys.argv[2:]} if sys.argv[2:] else {}))
    grace = sum(told[proof]["grace_us"] for proof in ("proof", "proof_front", "proof_old")) / 1000
    print("done", round(told["times"]["whole_ms"] - grace), round(grace))
except (releve.Refused, releve.Unfinished) as error:
    print("refused", error)
P
}
ways="user kernel"
[ "$(uname -m)" = x86_64 ] && [ -e /dev/kvm ] && ways="$ways guest"
for way in $ways; do
	for how in seen ${relay:+unseen}; do
		taskset -c "$last" tests/spin "$way" &
		spinner=$!
		sleep 0.5
		done=0 worst=0 longest=0 said= reliefs="1 2 3 4"
		[ "$way" = kernel ] && reliefs="1 2"
		for at in $reliefs; do
			next=$b; [ "$(cat /sys/module/virtax_host/version)" = "$(modinfo -F version "$b")" ] && next=$a
			if [ $how = seen ]; then out=$(one "$next"); else out=$(one "$next" "$relay" 5); fi
			case $out in
			done*)
				done=$((done + 1))
				read -r _ took grace <<<"$out"
				[ "$took" -gt "$worst" ] && worst=$took
				[ "$grace" -gt "$longest" ] && longest=$grace ;;
			*) said=$out; lsmod | grep -q '^virtax_carry' && ./releve recover ;;
			esac
		done
		if kill -0 $spinner 2>/dev/null && [ $done = $(wc -w <<<"$reliefs") ] && [ "$worst" -lt 3000 ]
		then echo "ok    a task that spins ($way, $how): $done reliefs, $worst ms at most, and $longest ms of the kernel's own wait"
		else echo "WRONG a task that spins ($way, $how): $done reliefs of ${reliefs##* }, $worst ms at most. ${said:-$out}"; bad=1; fi
		kill $spinner; wait $spinner 2>/dev/null
	done
done
exit $bad
