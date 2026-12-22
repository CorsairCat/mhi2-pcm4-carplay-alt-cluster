# Documentation

Start with [installation through M.I.B.](INSTALL_WITH_MIB.md) or
[building and porting to another car](BUILD_AND_PORT.md).
To collect firmware from a car for a new port, use the [firmware export card](FIRMWARE_EXPORT.md).
The [latest public release](https://github.com/CorsairCat/mhi2-pcm4-carplay-alt-cluster/releases/latest)
contains the wired SD cards. Experimental wireless trial notes are available
for [CN MU0815](CN_MU0815_RUNTIME_TRIAL.md) and [US MU1476](US_MU1476_RUNTIME_TRIAL.md).
The wireless stack is built per region from shared parts; see [region porting](REGION_PORTING.md).
The [CN K0816 / MU0815 port record](CN_K0816_MU0815_PORT.md) covers the
firmware, Java, wireless and recovery changes from US MU1476 to CN Full R2.
The [EU K5126_1 / MU1394 wired port record](EU_K5126_MU1394_WIRED_PORT.md)
covers the wired Alt Screen release through v0.4.2.
The [v0.4 wired release audit](research/PCM4_V04_WIRED_RELEASE_AUDIT_20261214.md)
checks the CN, EU and US ZIPs against the returned vehicle logs.
The [complete installer reference](../wired/installer/COMPLETE_INSTALL.md) records current payload/recovery behavior.
The regional menu offers **Install Wired CarPlay + Alt Screen** and
**Install Alt Screen without CAR page**.

[Safe-area configuration](../wired/installer/SAFE_AREA.md) covers next-connection profile changes.

## Engineering archive

These dated notes preserve the investigation and earlier implementation states.
Use the complete install guide for the current SD workflow; historical claims
and test results apply to the versions named in each document.

- [Delayed override loss: upstream research](research/AUDI_PCM4_DELAYED_OVERRIDE_LOSS_20261101.md)
- [Remaining Audi / PCM4 differences after menu19](research/AUDI_PCM4_MENU19_DIFFERENCES_20261031.md)
- [Audi method versus Porsche PCM4: port feasibility](research/AUDI_PCM4_METHOD_COMPARISON.md)
- [Audi / PCM4 disconnect and reconnect review](research/AUDI_PCM4_RECONNECT_REVIEW_20261031.md)
- [Why the PCM4 stages failed, compared with Audi](research/AUDI_PCM4_RUNTIME_FAILURE_COMPARISON_20261031.md)
- [CarPlay auxiliary stream limitations versus menu19](research/CARPLAY_AUX_LIMITATIONS_MENU19_20261031.md)
- [PCM4 MU1476 iPhone auxiliary-session hook investigation](research/IPHONE_SESSION_HOOKS_MU1476.md)
- [PCM4 MU1476 Java composition and displayable candidates](research/JAVA_COMPOSITION_MU1476.md)
- [MU1476 native output and projection-context trace](research/NVSS_OUTPUT_CONTEXT_TRACE_MU1476.md)
- [Apple Maps layout review](research/PCM4_APPLE_MAPS_LAYOUT_REVIEW_20261101.md)
- [PCM4 and Audi: full flow and remaining recovery work](research/PCM4_AUDI_FULL_FLOW_COMPARISON_20261101.md)
- [Porsche PCM4 CarPlay instrument-cluster display — requirements and research](research/PCM4_CARPLAY_CLUSTER_RESEARCH.md)
- [Native CarPlay settings in the PCM4 CAR menu: assessment and plan](research/PCM4_CARPLAY_NATIVE_MENU_PLAN_20261101.md)
- [PCM4 live cluster options — 2026-11-01](research/PCM4_CLUSTER_OPTIONS_20261101.md)
- [PCM4 cluster content selection — 2026-11-01](research/PCM4_CLUSTER_VIEW_20261101.md)
- [Delayed override loss: critical-path audit](research/PCM4_CRITICAL_PATH_AUDIT_20261101.md)
- [Other causes of persistent takeover loss](research/PCM4_DELAYED_FAILURE_OTHER_POSSIBILITIES_20261101.md)
- [MU1476 saved firmware firewall review](research/PCM4_FIREWALL_FIRMWARE_REVIEW_20261031.md)
- [Five-second incomplete-packet deadline: r8-menu20-frame-deadline](research/PCM4_FRAME_DEADLINE_20261101.md)
- [PCM4 circular layout test candidate](research/PCM4_LAYOUT121_UPDATE_20261101.md)
- [PCM4 MU1476 display port — engineering record](research/PCM4_MU1476_DISPLAY_PORT.md)
- [PCM4 native settings and steering-wheel media feasibility](research/PCM4_NATIVE_SETTINGS_STEERING_20261101.md)
- [r8-menu20-parity: recovery implementation and later upgrade](research/PCM4_PARITY_UPGRADE_20261101.md)
- [Macan PCM4 versus PCM5/MH2P layout investigation](research/PCM4_PCM5_MACAN_LAYOUT_COMPARISON_20261101.md)
- [Stage5 return and Audi-style performance tracking](research/PCM4_PERFORMANCE_STAGE5_20261101.md)
- [Bounded local-video reconnect: r8-menu20-reconnect-grace](research/PCM4_RECONNECT_GRACE_20261101.md)
- [menu20 recovery build and binary upgrade](research/PCM4_RECOVERY_UPGRADE_20261101.md)
- [Resource ownership and OEM lockup audit — 2026-11-01](research/PCM4_RESOURCE_LEAK_OEM_LOCKUP_AUDIT_20261101.md)
- [Returned SD: override absent, 2026-11-01](research/PCM4_RETURNED_NO_OVERRIDE_20261101.md)
- [PCM4 native route guidance and speed limits — offline feasibility](research/PCM4_RGI_FEASIBILITY_20261101.md)
- [MU1476 settings construction and storage inspection](research/PCM4_SETTINGS_CONSTRUCTION_STORAGE_20261102.md)
- [Simplified automatic supervision: r8-menu20-shell-fixes](research/PCM4_SHELL_SUPERVISION_20261101.md)
- [Shell supervisor failure-path audit](research/PCM4_SHELL_SUPERVISOR_FAILURE_AUDIT_20261101.md)
- [Shell supervisor failure handling: r8-menu20-shell-fixes](research/PCM4_SHELL_SUPERVISOR_FIXES_20261101.md)
- [Startup logic comparison after returned no-override test](research/PCM4_STARTUP_LOGIC_COMPARISON_20261101.md)
- [Delayed-loss follow-up: r8-menu20-stream-progress](research/PCM4_STREAM_PROGRESS_RECOVERY_20261101.md)
