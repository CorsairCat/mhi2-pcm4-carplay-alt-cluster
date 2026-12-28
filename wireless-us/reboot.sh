#!/bin/sh
# Reboot utility (GEM Advanced: "Reboot PCM (in 5 seconds)"), instead of
# holding the power button. Runs on MMX (entry.sh dispatch).
# The restart is the stock one M.I.B.'s "Reboot unit" uses (MIB-Wiki, GPL-2.0):
# the IOC tool on RCC, /usr/apps/mib2_ioc_flash reboot, which restarts the
# whole unit. This script re-implements it: refuse while a CarPlay install,
# upgrade or restore (or an M.I.B. flash or backup) is running, sync, and
# start the restart a few seconds later in the background so that GEM can
# show this screen first.
set -u
export PATH=/proc/boot:/bin:/usr/bin:/usr/sbin:/sbin:/mnt/app/armle/bin:/mnt/app/armle/usr/bin:/mnt/app/armle/usr/sbin
export LD_LIBRARY_PATH=/mnt/app/root/lib-target:/mnt/eso/lib:/eso/lib:/mnt/app/usr/lib:/mnt/app/armle/lib:/mnt/app/armle/lib/dll:/mnt/app/armle/usr/lib
unset LD_PRELOAD 2>/dev/null || :

# Host tests: a fake unit root whose bin/ holds pidin and on.
prefix=${PCM4_WIRELESS_ROOT_PREFIX:-}
[ -z "$prefix" ] || PATH=$prefix/bin:$PATH
delay=${PCM4_REBOOT_DELAY:-5}
case "$delay" in ''|*[!0-9]*) delay=5 ;; esac
tool=/usr/apps/mib2_ioc_flash

refuse() {
    echo "REFUSED: $1 Nothing restarted."
    exit 2
}

[ ! -d "$prefix/ramdisk/var/run/.pcm4-wireless-install" ] ||
    refuse 'a wireless CarPlay action is running; wait for it to finish.'
for f in flash backup rccd svm vim ambient; do
    [ ! -e "$prefix/net/rcc/dev/shmem/$f.mib" ] || refuse "an M.I.B. $f job is running."
done
# The process list holds the HMI command line (VIN): only counted, never kept.
# The [p] keeps this grep from matching its own command line.
running=$(pidin ar 2>/dev/null | grep -c -e '[p]cm4-wireless/carplay.sh' -e '[p]cm4-wireless/manage.sh' -e '[p]cm4ac-kit/wired/') || :
[ "${running:-0}" = 0 ] || refuse 'a CarPlay install, upgrade or restore is running; wait for it to finish.'
[ -f "$prefix/net/rcc$tool" ] || refuse "the stock restart tool (RCC $tool) is missing; hold the power button instead."

sync 2>/dev/null || :
echo "Restarting the PCM in $delay seconds."
echo 'If it has not restarted within 30 seconds, hold the power button.'
# GEM may end this script's process group once the screen returns; the
# restart ignores HUP and TERM.
(
    trap '' 1 15
    sleep "$delay"
    sync 2>/dev/null || :
    on -f rcc "$tool" reboot
) </dev/null >/dev/null 2>&1 &
exit 0
