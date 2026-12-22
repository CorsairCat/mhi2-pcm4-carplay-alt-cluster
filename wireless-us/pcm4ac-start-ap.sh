#!/bin/sh
# pcm4ac 0.7.3: the stock /eso/telephone/start-ap.sh (pcm4ac-start-ap.stock),
# run by connectionmanager at each hotspot start, with one change: the WMM
# aggregation table also allows A-MPDU for the video access category (TID 4/5),
# which carries the CarPlay screen and audio. pcm4ac-wifi-ap.sh links this copy
# over the stock path for one boot only (ln -sP, RAM). The table is set here,
# while the hotspot is stopped: the firmware refuses it once a phone has joined
# (our daemon's later call failed in every CN session where the phone was faster).
# If the firmware refuses our table, the stock table is set as before.
# param1 = 0 - disable listen before talk
#          1 - enable listen before talk
# param2 = config file path + name
U=${PCM4_UAPUTL:-/mnt/app/armle/sbin/uaputl}
log=${PCM4_WIFI_AP_LOG:-/ramdisk/var/run/pcm4-wireless/wifi-ap.log}

# if AP is started, then stop it.
if [[ `$U sys_cfg_bss_status` = "BSS status = started" ]]; then
	$U bss_stop
fi

# set new configuration.
$U sys_config $2

# enable listen before talk (ED-MAC) if needed.
if [[ $1 != "0" ]]; then
	$U hostcmd /eso/telephone/ed_mac_ctrl.conf ed_mac_enable
fi

# disable deep sleep mode.
$U deepsleep 0

# set coexistence configuration.
$U coex_config /eso/telephone/coex.cfg

# pcm4ac: packet aggregation for every WMM category, video (TID 4/5) included.
if $U aggrpriotbl 2 255 0 255 1 255 3 255 4 255 5 255 255 255 255 255 >/dev/null 2>&1; then
	echo "start-ap: hotspot start (listen-before-talk $1): video aggregation table set" >> "$log" 2>/dev/null
	exit 0
fi
echo "start-ap: hotspot start (listen-before-talk $1): video aggregation table refused; stock table" >> "$log" 2>/dev/null
# disable packet aggregation for WMM video streams.
$U aggrpriotbl 2 255 0 255 1 255 3 255 255 255 255 255 255 255 255 255
