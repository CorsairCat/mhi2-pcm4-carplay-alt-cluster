#!/bin/sh
# pcm4ac 0.7.3: the stock /eso/telephone/start-ap.sh (pcm4ac-start-ap.stock),
# run by connectionmanager at each hotspot start. pcm4ac-wifi-ap.sh links this
# copy over the stock path for one boot only (ln -sP, RAM).
# 0.8.4: the stock table by default (no A-MPDU for video/voice, TID 4..7). Only
# with the CarPlay settings page switch "Wi-Fi video bundling" on (the keeper's
# /mnt/persist/pcm4-wireless/wifi-video-aggr.enabled) is the 0.7.3 table tried:
# A-MPDU also for the video access category (TID 4/5). It is set here, while
# the hotspot is stopped, because the firmware refuses it once a phone has
# joined; if refused, the stock table is set. 0.8.0-0.8.4-rc2 always set it;
# the 0.8.x frame-rate drop over Wi-Fi followed it. The Block Ack window is not
# touched (stock receive window 16).
# param1 = 0 - disable listen before talk
#          1 - enable listen before talk
# param2 = config file path + name
U=${PCM4_UAPUTL:-/mnt/app/armle/sbin/uaputl}
log=${PCM4_WIFI_AP_LOG:-/ramdisk/var/run/pcm4-wireless/wifi-ap.log}
aggr=${PCM4_WIFI_VIDEO_AGGR:-/mnt/persist/pcm4-wireless/wifi-video-aggr.enabled}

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

# pcm4ac: video bundling only when the setting is on.
if [ -f "$aggr" ]; then
	if $U aggrpriotbl 2 255 0 255 1 255 3 255 4 255 5 255 255 255 255 255 >/dev/null 2>&1; then
		echo "start-ap: hotspot start (listen-before-talk $1): video bundling on (setting): video aggregation table set" >> "$log" 2>/dev/null
		exit 0
	fi
	echo "start-ap: hotspot start (listen-before-talk $1): video bundling on (setting): video aggregation table refused; stock table" >> "$log" 2>/dev/null
else
	echo "start-ap: hotspot start (listen-before-talk $1): video bundling off: stock table" >> "$log" 2>/dev/null
fi
# disable packet aggregation for WMM video streams.
$U aggrpriotbl 2 255 0 255 1 255 3 255 255 255 255 255 255 255 255 255
