#!/bin/bash
# The authors' own test suite of virtax_host, on the official module, left
# alone or with one relief after another under it. The results must be the
# same, but for what the notes in results/official-suite.md say.
#
#   usage: official_suite.sh build                        fetch their source, build their tests (as a user)
#          official_suite.sh without LOG                  run them on the module loaded (as root)
#          official_suite.sh with LOG MODULE.ko...        the same, changing between these all along
#
# Their tests that need a module built with their test hooks are left out, by
# their own list. Building takes Rust 1.100 and Zig 0.17.1 in the PATH.
# SUITE is the release whose tests they are: 0.1.30, or 0.1.22 for reliefs between
# 0.1.22 and 0.1.24, which convert every structure each time.
#
# Two of their tests ask something of the machine: at least four threads, even
# on two processors, and mappings of /dev that may be made executable, which
# a noexec /dev (GitHub's runners have one) refuses.
#
# One of them that fails may leave its program waiting for ever: they get
# twenty-five minutes, more than twice what they take.
cd "$(dirname "$0")/.." || exit 1
version=${SUITE:-0.1.30} source=$PWD/modules/source target=$PWD/modules/target
suite=$PWD/modules/memory-suite
case $1 in
build)
	[ -d "$source" ] || git clone -q --depth 1 --branch v$version https://github.com/boxd-sh/virtax "$source" || exit 1
	cd "$source" || exit 1
	built=$(VIRTAX_MODULE_TEST_HOOKS=1 CARGO_TARGET_DIR=$target cargo test --locked --package virtax-host-module \
		--test memory --no-run --message-format=json) || exit 1
	cp "$(grep -o '"executable":"[^"]*/memory-[^"]*"' <<<"$built" | tail -1 | cut -d'"' -f4)" "$suite"
	exit ;;
with | without) ;;
*) sed -n '2,/^cd /p' "$0" | grep '^#'; exit 2 ;;
esac
how=$1 log=$2
shift 2
skips=()
while read -r name; do case $name in '' | '#'*) ;; *) skips+=(--skip "$name") ;; esac; done <"$source/worker/kernel/tests/memory/hooked"
scratch=$(mktemp -d /var/tmp/releve-suite.XXXX)
if findmnt -no OPTIONS /dev | grep -qw noexec; then mount -o remount,exec /dev; fi
# Two of their tests only go on for as long as they are told: less than the minutes they have by default.
env VIRTAX_TRY_QUIET=1 VIRTAX_TRY_DIR="$scratch" VIRTAX_TRY_AWAY_DIR="$scratch" VIRTAX_TRY_FREEZE_SECONDS=30 \
	VIRTAX_TRY_THREADS="$(($(nproc) > 4 ? $(nproc) : 4))" \
	VIRTAX_TRY_LOCKING_SECONDS=20 timeout -s KILL 1500 "$suite" --ignored --nocapture --test-threads 1 "${skips[@]}" >"$log" 2>&1 &
tests=$!
swaps=0 refused=0
while [ "$how" = with ] && kill -0 $tests 2>/dev/null; do
	now=$(cat /sys/module/virtax_host/version)
	next=$(for module in "$@"; do [ "$(modinfo -F version "$module")" = "$now" ] || echo "$module"; done | shuf -n1)
	if ./releve swap --json "${next:-$1}" >>"$log.swaps" 2>"$log.said"; then swaps=$((swaps + 1))
	else refused=$((refused + 1)); tail -1 "$log.said" >>"$log.refused"; fi
	sleep 0.3
done
wait $tests
rm -rf "$scratch"
echo "$how reliefs: $(grep '^test result' "$log" | tail -1); $swaps done, $refused refused"
grep -q "^test result.* $((${#skips[@]} / 2)) filtered out" "$log" || { echo "they did not end. The last was:"; grep '^test ' "$log" | tail -1 | cut -c1-200; exit 1; }
grep -B400 '^failures:' "$log" >/dev/null && sed -n '/^failures:$/,/^test result/p' "$log" | grep '^    ' | sort -u
true
