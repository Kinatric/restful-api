#!/usr/bin/env bash
set -euo pipefail
root=$(cd -- "$(dirname -- "$0")/.." && pwd)
dest=/opt/kinatric_httpd
unit=kinatric_httpd.service
config=/etc/kinatric/kinatric_httpd.json
if [[ $# -gt 1 ]]; then
    echo "Usage: sudo bash deploy/install.sh [service-user]" >&2
    exit 2
fi
if [[ $EUID -ne 0 ]]; then echo "Installation requires root." >&2; exit 1; fi
user=${1:-$(systemctl show kinatric_gateway.service -p User --value)}
if [[ -z $user || ! $user =~ ^[a-zA-Z0-9._-]+$ || $(id -u "$user") == 0 ]]; then
    echo "Supply an existing non-root service account." >&2
    exit 1
fi
group=$(id -gn "$user")
if [[ ! $group =~ ^[a-zA-Z0-9._-]+$ ]]; then echo "Unsupported service group." >&2; exit 1; fi

if [[ -x $root/bin/kinatric_httpd ]]; then
    arch=$(<"$root/deploy/target-arch")
    if [[ $arch != "$(uname -m)" ]]; then
        echo "Package targets $arch, this machine is $(uname -m)." >&2
        exit 1
    fi
    if ! ldd "$root/bin/kinatric_httpd" | awk '/not found/{print; missing=1} END{exit missing}'; then
        echo "Install the missing runtime libraries on the robot first." >&2
        exit 1
    fi
fi

if [[ ! -x $root/bin/kinatric_httpd ]]; then
    cmake --install "$root/build" --prefix "$dest"
elif [[ $root != "$dest" ]]; then
    for directory in bin lib web config deploy licenses; do
        install -d "$dest/$directory"
        cp -a -- "$root/$directory/." "$dest/$directory/"
    done
    install -m 0644 "$root/README.md" "$dest/README.md"
fi
template=$(<"$dest/deploy/$unit")
template=${template//@USER@/$user}
template=${template//@GROUP@/$group}
unit_file=$(mktemp)
config_tmp=
trap 'rm -f -- "$unit_file"; if [[ -n $config_tmp ]]; then rm -f -- "$config_tmp"; fi' EXIT

if [[ ! -e $config && ! -L $config ]]; then
    install -d "$(dirname -- "$config")"
    config_tmp=$(mktemp "$config.XXXXXX")
    gateway_pid=$(systemctl show kinatric_gateway.service -p MainPID --value)
    python3 - "$dest/config/kinatric_httpd.example.json" "$gateway_pid" > "$config_tmp" <<'PY'
import json
from pathlib import Path
import socket
import subprocess
import sys

config = json.loads(Path(sys.argv[1]).read_text())
config['device_id'] = socket.gethostname()
dds = config['dds']

try:
    command = Path(f'/proc/{int(sys.argv[2])}/cmdline').read_text().rstrip('\0').split('\0')
except FileNotFoundError:
    command = []

gateway_peer = None
for flag, value in zip(command[1::2], command[2::2]):
    if flag in ('--domain', '--external-domain'):
        dds['domain'] = int(value)
    elif flag == '--interface':
        dds['interface'] = value
    elif flag == '--peer':
        gateway_peer = value

interface = dds.get('interface')
if interface == 'lo':
    dds['peer'] = '127.0.0.1'
elif gateway_peer:
    # The local client discovers d2_edge at the board address, not its remote peer.
    lookup = ['ip', '-j', '-4', 'route', 'get', gateway_peer]
    if interface:
        lookup.extend(['oif', interface])
    result = subprocess.run(lookup, capture_output=True, text=True)
    if result.returncode == 0:
        route = json.loads(result.stdout)[0]
        if route.get('prefsrc'):
            dds['peer'] = route['prefsrc']
        if not interface and route.get('dev'):
            dds['interface'] = route['dev']

print(json.dumps(config, indent=2))
PY
    chgrp "$group" "$config_tmp"
    chmod 0640 "$config_tmp"
    if ! ln -- "$config_tmp" "$config" && [[ ! -e $config && ! -L $config ]]; then
        exit 1
    fi
fi

printf '%s\n' "$template" > "$unit_file"
install -m 0644 "$unit_file" "/etc/systemd/system/$unit"
systemctl daemon-reload
echo "Installed. Configuration: $config. Start with: sudo systemctl enable --now $unit"
