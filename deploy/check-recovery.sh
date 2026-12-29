#!/bin/sh
# Run as the logged-in Pi user. Only the disposable fixture collector is killed.
set -eu
binary=$(realpath "${1:-build/cmake/exo-collector}")
folder=$(mktemp -d)
unit=exomonitor-test-$$.service
db=$folder/test.db
cleanup() {
    systemctl --user stop "$unit" >/dev/null 2>&1 || true
    rm -f "$db" "$db-wal" "$db-shm" "$folder/tha"
    rmdir "$folder"
}
trap cleanup EXIT
wait_for() {
    for attempt in $(seq 1 20); do
        if [ -f "$db" ] && [ "$(sqlite3 -readonly "$db" "$1")" = 1 ]; then
            return
        fi
        sleep 1
    done
    journalctl --user -u "$unit" -n 15 --no-pager
    exit 1
}

echo bad > "$folder/tha"
systemd-run --user --unit="$unit" -p Restart=on-failure -p RestartSec=5 \
    "$binary" --quiet --database "$db" "$folder/tha"
wait_for "SELECT count(*) FROM events WHERE kind='sensor_fault' AND closed_at_ms IS NULL"
systemctl --user kill --signal=KILL --kill-whom=main "$unit"
sleep 6
systemctl --user is-active "$unit"
test "$(systemctl --user show "$unit" -p NRestarts --value)" = 1
echo "12 2750 2315 4130 5245 26381 102" > "$folder/tha"
wait_for "SELECT count(*) FROM events WHERE kind='sensor_fault' AND closed_at_ms IS NOT NULL"
test "$(sqlite3 -readonly "$db" 'SELECT count(*) FROM events')" = 1
sqlite3 -header -column -readonly "$db" 'SELECT kind,channel,opened_at_ms,closed_at_ms FROM events'
systemctl --user stop "$unit"
test "$(sqlite3 -readonly "$db" 'PRAGMA quick_check')" = ok
