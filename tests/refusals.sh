#!/bin/bash
# Every way a relief can stop, one after the other, on a host with running
# machines. After each, the module the machines had must have them still, under
# its own name, with the relay gone.  usage: refusals.sh OLD.ko NEW.ko
cd "$(dirname "$0")/.." || exit 1
old=$1 new=$2 bad=0
state() { echo "$(cat /sys/module/virtax_host/version) $(xxd -p -s 16 /sys/module/virtax_host/notes/.note.gnu.build-id | tr -d '\n') $(ls /dev/virtax-* | tr '\n' ' ')$(lsmod | grep -c '^virtax')"; }
[ "$(cat /sys/module/virtax_host/version)" = "$(modinfo -F version "$old")" ] || ./releve swap "$old" >/dev/null || exit 1
before=$(state)
check() { # NAME WANTED_WORDS OUTPUT
	local after; after=$(state)
	if [ "$after" = "$before" ] && grep -q "$2" <<<"$3"; then echo "ok    $1: $(grep -h refused <<<"$3" | cut -c1-150)"
	else echo "WRONG $1: $3"; echo "      before $before"; echo "      after  $after"; bad=1; fi
}
for step in 1 2 3 4 5; do check "stopped at step $step" "stopped on purpose at step $step" "$(./releve swap --fail-at $step "$new" 2>&1)"; done
check "a file that is not the module" "is not virtax_host" "$(./releve swap carry/virtax_carry.ko 2>&1)"
exit $bad
