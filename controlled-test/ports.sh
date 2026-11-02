#!/bin/sh
# Observe rules/interfaces/process descriptors; briefly bind/listen/close probes.
# No firewall changes, outbound service connections, service stops or app writes.
set -eu
script_dir=$(cd "$(dirname "$0")" && echo "$PWD")
helper="$script_dir/../pcm4tools.exe"
[ -x "$helper" ] || helper="$script_dir/bin/pcm4tools.exe"
[ -x "$helper" ] || { echo 'MISSING port-check helper'; exit 2; }
mode=${1-ports}
case "$mode" in
    ports) exec "$helper" ports-quick ;;
    ports-require-free) exec "$helper" ports-quick-require-free ;;
    ports-full) mode=ports ;;
    *) exit 2 ;;
esac
echo 'PORT DIAGNOSTICS: saved policy is not proof of active rules'
for path in /etc/pf.conf /etc/pf.ppp0.conf /etc/pf.mlan0.conf /etc/pf.ecm0.conf /etc/inetd.conf /etc/services; do
    if [ -f "$path" ]; then echo "FILE: $path";cat "$path" || echo "READ FAILED: $path";fi
done
for tool in /armle/sbin/pfctl /mnt/app/armle/sbin/pfctl; do
    if [ -x "$tool" ]; then
        echo 'ACTIVE PF STATUS';"$tool" -s info || echo 'PF status query failed'
        echo 'ACTIVE PF RULES';"$tool" -sr || echo 'PF rules query failed'
        break
    fi
done
if command -v ifconfig >/dev/null 2>&1; then
    echo 'INTERFACES';ifconfig -a || echo 'Interface query failed'
fi
if command -v netstat >/dev/null 2>&1; then
    echo 'SOCKET TABLE';netstat -an || echo 'Socket table query failed'
else echo 'netstat unavailable; bind checks do not identify service owners';fi
echo 'PROCESSES';pidin ar || echo 'Process query failed'
echo 'PROCESS FILE DESCRIPTORS (may not map sockets to ports)'
pidin fd || echo 'Descriptor query unavailable/failed'
"$helper" "$mode"
