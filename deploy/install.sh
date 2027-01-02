#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
test "$(id -u)" = 0 || { echo "Run with sudo sh deploy/install.sh" >&2; exit 1; }
test -x build/cmake/exo-collector || { echo "Build the collector first." >&2; exit 1; }
getent group exosensepi >/dev/null
if ! id exomonitor >/dev/null 2>&1; then
    useradd --system --user-group --no-create-home --home-dir /var/lib/exomonitor \
        --shell /usr/sbin/nologin exomonitor
fi
test "$(id -u exomonitor)" != 0
test "$(id -gn exomonitor)" = exomonitor
if systemctl is-active --quiet exomonitor && test -f /var/lib/exomonitor/history.db; then
    backup=$(mktemp -d /var/backups/exomonitor.XXXXXXXX)
    sqlite3 -readonly /var/lib/exomonitor/history.db ".backup '$backup/history.db'"
    test "$(sqlite3 -readonly "$backup/history.db" 'PRAGMA quick_check')" = ok
    echo "Verified pre-update backup in $backup"
fi
mkdir -p /etc/exomonitor
install -m 0644 deploy/microphone.conf /etc/exomonitor/microphone.conf
install -m 0755 build/cmake/exo-collector /usr/local/bin/exo-collector.new
mv /usr/local/bin/exo-collector.new /usr/local/bin/exo-collector
systemd-analyze verify deploy/exomonitor.service
install -m 0644 deploy/exomonitor.service /etc/systemd/system/exomonitor.service
systemctl daemon-reload
systemctl enable exomonitor.service
systemctl restart exomonitor.service
systemctl is-active exomonitor.service
