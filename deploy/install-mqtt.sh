#!/bin/bash
# Optional publisher only. Never activate or restart any service here.
set -euo pipefail
cd "$(dirname "$0")/.."
[[ $EUID == 0 ]] || { echo "Run with sudo bash deploy/install-mqtt.sh"; exit 1; }
umask 077
config=/etc/exomonitor
base=/opt/exomonitor-mqtt
getent group exomonitor >/dev/null
/usr/bin/python3 -IBc 'from paho.mqtt.client import CallbackAPIVersion'
install -d -m 0755 "$config" "$base"

if [[ ! -e $config/mqtt.conf && ! -e $config/mqtt.password ]]; then
    read -rp "Device ID [device01]: " device
    device=${device:-device01}
    [[ $device =~ ^[a-zA-Z0-9_-]{1,48}$ ]] || { echo "Use 1-48 letters, digits, - or _."; exit 1; }
    read -rp "Broker hostname or IP [127.0.0.1]: " host
    host=${host:-127.0.0.1}
    default_port=8883
    if [[ $host == 127.0.0.1 || $host == ::1 ]]; then default_port=1883; fi
    read -rp "Broker port [$default_port]: " port
    port=${port:-$default_port}
    [[ $port =~ ^[1-9][0-9]{0,4}$ && $port -le 65535 ]] || { echo "Invalid port."; exit 1; }
    read -rp "Publisher username [exomonitor]: " username
    read -rsp "Publisher password: " password
    echo
    [[ -n $password ]] || { echo "Password required."; exit 1; }
    printf '%s\n' "$password" > "$config/mqtt.password"
    unset password
    printf '[device]\nid = %s\n\n[broker]\nhost = %s\nport = %s\nusername = %s\n' \
        "$device" "$host" "$port" "${username:-exomonitor}" > "$config/mqtt.conf"
else
    echo "Keeping existing MQTT configuration and password."
    [[ -s $config/mqtt.conf && -s $config/mqtt.password ]] || {
        echo "Check both mqtt.conf and mqtt.password in $config before retrying."
        exit 1
    }
fi

if ! id exomonitor-mqtt >/dev/null 2>&1; then
    useradd --system --user-group --no-create-home --shell /usr/sbin/nologin exomonitor-mqtt
fi
[[ $(id -gn exomonitor-mqtt) == exomonitor-mqtt && $(id -u exomonitor-mqtt) != 0 ]]
chown root:root "$config/mqtt.password"
chmod 0600 "$config/mqtt.password"
chown root:exomonitor-mqtt "$config/mqtt.conf"
chmod 0640 "$config/mqtt.conf"
install -m 0644 mqtt/publisher.py "$base/publisher.py"
systemd-analyze verify deploy/exomonitor-mqtt.service
install -m 0644 deploy/exomonitor-mqtt.service /etc/systemd/system/
systemctl daemon-reload
echo "Publisher installed. See docs/mqtt.md for broker setup, activation and updates."
