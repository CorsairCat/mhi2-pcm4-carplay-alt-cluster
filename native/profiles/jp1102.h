/* Experimental PCM 4.1 POG24. Select explicitly with -include profiles/jp1102.h.
 * JP hashes, 971 panel geometry based on zer0belisk's MU1416 measurements.
 * A separate opt-in HMI context keeps the factory 76 declaration untouched. */
#ifdef PCM4_PROFILE_H
#error Conflicting PCM4 profile
#endif
#define PCM4_PROFILE_H
#define PCM4_JP_POG24 1
/* Default to initialURL for map-only. The DB build also accepts live layout changes. */
#ifndef PCM4_JP_DYNAMIC_SCENES
#define PCM4_JP_INITIAL_MAP 1
#endif
#define PCM4_CFG_OUTPUT 1
#define PCM4_CFG_LAYER 58
#define PCM4_CFG_CONTEXT 900
#define PCM4_PANEL_W 800
#define PCM4_PANEL_H 480
#define PCM4_CFG_WIDTH 1200
#define PCM4_CFG_HEIGHT 720
#define PCM4_CFG_FPS 30
#define PCM4_CFG_PRIORITY 100
#define PCM4_CFG_SAFE_X 15
#define PCM4_CFG_SAFE_Y 15
#define PCM4_CFG_SAFE_W 1170
#define PCM4_CFG_SAFE_H 570
#define PCM4_CFG_PHYSICAL_WIDTH_MM 90
#define PCM4_CFG_PHYSICAL_HEIGHT_MM 54
#define PCM4_CFG_PORT 19820
#define PCM4_CFG_TIMEOUT 1500
#define PCM4_CFG_NVSS_HASH "b57f3eb1697c6846d06a1c546ad8b06834c630ccfac88c6ea6787dd5ccc41475"
#define PCM4_CFG_AIRPLAY_HASH "816f1fa8b333ca091676cea65d405f36adb82ceee5119eb6f8f99538678b527a"
#define PCM4_CFG_MARKER "/tmp/pcm4-cluster-ready"
#define PCM4_JP_MAP_URL "maps:/car/instrumentcluster/map?showETA=no&maneuverLayout=no&showSpeedLimit=no"
