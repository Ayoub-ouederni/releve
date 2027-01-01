#!/bin/bash
# Makes the server it runs on a Virtax of one node, as the documentation says
# (docs.virtax.dev/setup/one-server), shows one relief, and runs `releve judge`. For a
# fresh server with KVM, a kernel of 6.17 or later and passwordless sudo: a
# rented one, or a GitHub runner (.github/workflows/judge.yml).
#
#   usage: on_this_server.sh [what `releve judge` takes...]
#   VIRTAX_VERSION   the release to install (0.1.30), POOL its disk pool's size (64GiB)
#   KEEP             the memory machines may hold (384MiB, say): what is over it goes to a
#                    file of AWAY (4GiB), as Virtax's own put_away does. Left out: no limit
set -euo pipefail
here=$(cd "$(dirname "$0")/.." && pwd)
base=https://storage.googleapis.com/virtax-releases version=${VIRTAX_VERSION:-0.1.30}
state=$HOME/virtax-one

sudo apt-get update -qq
sudo apt-get install -y -qq "linux-headers-$(uname -r)" build-essential dwarves dkms dpkg-dev openssh-server jq >/dev/null
[ -e /dev/kvm ] || { echo "no /dev/kvm here"; exit 1; }

if ! systemctl is-active -q virtax-worker.service; then
	mkdir -p "$state" "$HOME/.ssh"
	cd "$state"
	curl -fsSL $base/install-virtax-install.sh | VIRTAX_VERSION=$version sh
	# The installer goes by ssh even to the host it is on.
	[ -f "$HOME/.ssh/id_ed25519" ] || ssh-keygen -q -t ed25519 -N "" -f "$HOME/.ssh/id_ed25519"
	cat "$HOME/.ssh/id_ed25519.pub" >>"$HOME/.ssh/authorized_keys"
	chmod 700 "$HOME/.ssh" && chmod 600 "$HOME/.ssh/authorized_keys"
	sudo systemctl start ssh
	read -r card address < <(ip -j route get 1.1.1.1 | jq -r '.[0] | "\(.dev) \(.prefsrc)"')
	ssh-keyscan -H "$address" >>"$HOME/.ssh/known_hosts" 2>/dev/null
	./virtax-install init --example single-node
	sed -i -E -e "s|^ssh = .*|ssh = \"$USER@$address\"|" -e "s|^at = .*|at = \"$address\"|" \
		-e "s|^blocks = .*|blocks = [\"$address/32\"]|" -e "s|^addresses = \[.*|addresses = [\"$address\"]|" \
		-e "s|^outside = .*|outside = \"$card\"|" -e "s|^size = .*|size = \"${POOL:-64GiB}\"|" \
		-e "s|^version = .*|version = \"$version\"|" cluster.toml
	[ -z "${KEEP:-}" ] || sed -i "/^outside = /a put_away = { file = \"/var/lib/virtax/put-away\", size = \"${AWAY:-4GiB}\", keep = \"$KEEP\" }" cluster.toml
	./virtax-install up cluster.toml
fi
if ! command -v vx >/dev/null; then
	mkdir -p "$HOME/.local/bin"
	curl -fsSL $base/install-vx.sh | VIRTAX_VERSION=$version VIRTAX_INSTALL_DIR="$HOME/.local/bin" sh
	export PATH=$HOME/.local/bin:$PATH
fi
VIRTAX_API=$(ip -j route get 1.1.1.1 | jq -r '.[0].prefsrc') VIRTAX_API_KEY=$(cat "$state/.virtax-state/api-key")
export VIRTAX_API VIRTAX_API_KEY

cd "$here"
make -C carry >/dev/null
[ -d modules ] || ./releve fetch
judge/one.py modules/0.1.22/virtax_host.ko "modules/$version/virtax_host.ko"
exec ./releve judge "$@"
