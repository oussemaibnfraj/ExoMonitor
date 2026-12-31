#!/bin/bash
# Run from a tested build on the Pi with offline wheels ready.
set -euo pipefail
cd "$(dirname "$0")/.."
[[ $EUID == 0 && -x build/cmake/exo-collector && -d wheels ]]
command -v openssl >/dev/null
command -v sqlite3 >/dev/null
systemd-analyze verify deploy/exomonitor.service deploy/exomonitor-api.service
install -d -m 0755 /etc/exomonitor
python3 -B api/password.py --init
sh deploy/install.sh
for attempt in {1..20}; do
    if [[ -S /run/exomonitor/control.sock && -e /var/lib/exomonitor/history.db-shm ]]; then break; fi
    sleep 1
done
bash deploy/install-api.sh "$@"
