#!/bin/bash
# Install the protected API after the collector has created its live database.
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

config=/etc/exomonitor
install -d -m 0755 "$config"
python3 -B api/password.py --init
install -d -m 0755 "$base/api"
python3 -m venv "$base/venv"
"$base/venv/bin/python" -m pip install --no-index --find-links=wheels --only-binary=:all: -r api/requirements.txt
install -m 0644 api/main.py api/commands.py api/password.py "$base/api/"
if [[ -f web/dist/index.html ]]; then
    install -d -m 0755 "$base/web/dist/assets"
    install -m 0644 web/dist/assets/* "$base/web/dist/assets/"
    install -m 0644 web/dist/index.html "$base/web/dist/"
fi
# Bind the LAN policy to the selected interface's current private IPv4 subnet.
address=$(ip -4 -o addr show dev "${1:-wlan0}" scope global | awk 'NR==1 {print $4}')
network=$(python3 -c 'import ipaddress, sys
ip = ipaddress.IPv4Interface(sys.argv[1])
if not ip.is_private or ip.network.prefixlen < 16 or ip.is_loopback:
    sys.exit("Expected a private LAN with at most 65536 addresses")
print(ip.network)' "$address")
ip=${address%/*}
(
    umask 077
    if [[ ! -s "$config/owner" ]]; then openssl rand -hex 32 > "$config/owner"; fi
    if [[ ! -s "$config/key.pem" || ! -s "$config/server.crt" ]] ||
       ! openssl x509 -in "$config/server.crt" -checkend 86400 -noout ||
       ! openssl x509 -in "$config/server.crt" -noout -ext subjectAltName | grep -Fqw "IP Address:$ip"; then
        openssl req -x509 -newkey rsa:3072 -nodes -days 365 -subj /CN=ExoMonitor \
            -addext "subjectAltName=IP:127.0.0.1,IP:$ip,DNS:$(hostname),DNS:$(hostname).local" \
            -keyout "$config/key.pem" -out "$config/server.crt"
    fi
)
chmod 0644 "$config/server.crt"
install -d "$units/exomonitor-api.service.d"
printf '[Service]\nIPAddressAllow=%s\nEnvironment=EXOMONITOR_LAN=%s\n' "$network" "$network" > "$units/exomonitor-api.service.d/lan.conf"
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

# Upgrade files created by earlier collector versions.
chmod 0710 "$state"
chmod 0640 "$db" "$db-wal" "$db-shm"
runuser -u exomonitor-api -- sqlite3 -readonly "$db" 'SELECT revision FROM settings'
install -m 0644 deploy/exomonitor-api.service "$units/"
systemctl daemon-reload
systemctl enable exomonitor-api
systemctl restart exomonitor-api
echo "Checking HTTPS on $ip (LAN $network)"
python3 deploy/check-live.py "$ip"
