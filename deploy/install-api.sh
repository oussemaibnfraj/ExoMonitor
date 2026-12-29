#!/bin/bash
# Install after the collector has created its live database.
set -euo pipefail
cd "$(dirname "$0")/.."
[[ $EUID == 0 ]] || { echo "Run with sudo bash deploy/install-api.sh" >&2; exit 1; }
base=/opt/exomonitor-api
state=/var/lib/exomonitor
db=$state/history.db
units=/etc/systemd/system
systemctl is-active --quiet exomonitor
[[ $(stat -c %U:%G "$state" "$db" | sort -u) == exomonitor:exomonitor ]]
if ! id exomonitor-api >/dev/null 2>&1; then
    useradd --system --user-group -G exomonitor --no-create-home --shell /usr/sbin/nologin exomonitor-api
fi
[[ $(id -gn exomonitor-api) == exomonitor-api ]]
[[ " $(id -Gn exomonitor-api) " == *" exomonitor "* ]]
[[ " $(id -Gn exomonitor-api) " != *" exosensepi "* ]]

install -d -m 0755 "$base/api"
python3 -m venv "$base/venv"
"$base/venv/bin/python" -m pip install --no-index --find-links=wheels --only-binary=:all: -r api/requirements.txt
install -m 0644 api/main.py "$base/api/"
systemd-analyze verify deploy/exomonitor-api.service

# Exercise two writer lifetimes with the real accounts in a disposable directory.
tmp=$(mktemp -d)
trap 'rm -f "$tmp"/test.db{,-wal,-shm}; rmdir "$tmp"' EXIT
chown exomonitor:exomonitor "$tmp"
chmod 0710 "$tmp"
for n in 1 2; do
    [[ ! -e $tmp/test.db-wal && ! -e $tmp/test.db-shm ]]
    coproc WRITER { umask 0027; runuser -u exomonitor -- stdbuf -oL sqlite3 -batch -bail "$tmp/test.db"; }
    pid=$WRITER_PID
    echo "PRAGMA journal_mode=WAL; CREATE TABLE IF NOT EXISTS t(x); INSERT INTO t VALUES($n); SELECT count(*) FROM t;" >&"${WRITER[1]}"
    read -rt 5 mode <&"${WRITER[0]}"
    read -rt 5 count <&"${WRITER[0]}"
    [[ $mode == wal && $count == "$n" ]]
    runuser -u exomonitor-api -- test ! -w "$tmp"
    for file in "$tmp"/test.db{,-wal,-shm}; do
        runuser -u exomonitor-api -- test ! -w "$file"
    done
    [[ $(runuser -u exomonitor-api -- sqlite3 -readonly "$tmp/test.db" 'SELECT count(*) FROM t') == "$n" ]]
    echo .quit >&"${WRITER[1]}"
    wait "$pid"
done
echo "Read-only WAL checks passed across writer restart."

# Keep the running collector uninterrupted. Apply the same modes at next boot.
install -d "$units/exomonitor.service.d"
printf '[Service]\nStateDirectoryMode=0710\nUMask=0027\n' > "$units/exomonitor.service.d/api-reader.conf"
chmod 0710 "$state"
chmod 0640 "$db" "$db-wal" "$db-shm"
runuser -u exomonitor-api -- sqlite3 -readonly "$db" 'SELECT id FROM measurements ORDER BY id DESC LIMIT 1'
install -m 0644 deploy/exomonitor-api.service "$units/"
systemctl daemon-reload
systemctl enable exomonitor-api
systemctl restart exomonitor-api
curl -fsS --retry 5 --retry-connrefused --retry-delay 1 http://127.0.0.1:8000/api/v1/sensors/latest
echo
