# PCM4 live cluster options — 2026-11-01

Candidate: r8-menu20-cluster-options, based on r8-menu20-cluster-view.

GEM -> PCM4_tests -> PCM4_Cluster_View retains the combined/map-only/card-only
choices and adds Speed limit ON/OFF and Arrival info (ETA) ON/OFF.
GEM -> PCM4_tests -> PCM4_Turn_Card adds LEFT, TOP, RIGHT and AUTOMATIC.
Each selection is independent and persists across PCM restarts.

The Audi implementation explicitly selects rightAligned by default. Our previous
release omitted maneuverLayout, leaving placement to the iPhone. This release
preserves that automatic default; RIGHT explicitly requests Audi's setting.
Source: https://github.com/luka-dev/mib2q-carplay-rgi/issues/81

Speed limit writes showSpeedLimit=yes/no; arrival info writes showETA=yes/no.
Placement writes maneuverLayout=leftAligned/topAligned/rightAligned; automatic
omits maneuverLayout. Missing/invalid settings omit the corresponding query
parameter. Existing installations retain their previous behavior until an action
is selected. There is no unconditional change to speed-limit or ETA defaults.
Example: maps:/car/instrumentcluster?showSpeedLimit=yes&showETA=yes&maneuverLayout=topAligned

These are requests for iPhone-rendered video content. Rendering depends on iOS,
navigation application, route state and geometry. They do not return numerical
speed-limit or ETA metadata. Map-only has no turn card to position. A selected
placement remains saved when changing back to the combined/card scene. Card-only
and map-only scenes may omit unsupported elements despite accepting the request.
Arrival info controls the requested ETA display, not turn-by-turn directions.
No claim that an accepted URL guarantees visible content or a specific physical
position on the round Porsche display.

## Installation and live use

The new hook and scripts require a matched package upgrade through the existing
Stage5 stop/restart/restore/install/probe/enable/restart procedure. Preserve the
installed release's recovery backup. Replacing SD files does not update an
already loaded hook. Follow PCM4_CLUSTER_VIEW_20261101.md for upgrade context.
After installing the matched release, these are live actions: no PCM restart,
renderer restart or phone replug is requested for ordinary setting changes.
With no active enabled session, selections apply on the next enabled connection.
They do not enable projection automatically.

Settings in /mnt/app/root/pcm4-projection:
- cluster-view: map-card, map-only or card-only (existing setting).
- speed-limit: on or off; absent means no override.
- arrival-info: on or off; absent means no override.
- turn-card-placement: left, top, right or auto; absent means auto.

GEM verifies installed identities and serializes actions. Each explicit action
atomically replaces only its setting, with app RW then flush/RO cleanup including
failure paths. The command worker reads four bounded files every 500ms outside
its lifecycle mutex. A change waits for an in-flight command, sends showUI on the
existing session/UUID and then requests a keyframe through the unchanged Audi
control core. No STOP is added. Existing retry and stale-completion protections
remain. Identical settings do not continuously retry an exhausted request.

Source health keeps cluster_layout_* as scene numbers (0 combined, 1 map, 2 card,
3 unknown), and adds cluster_profile_* for desired/sent/acknowledged complete
profiles. Bit fields: scene 0–1; speed 2–3 (0 default, 1 on, 2 off); ETA 4–5
(same encoding); placement 6–7 (0 auto, 1 left, 2 top, 3 right).
An acknowledgement is control-plane evidence, not proof of visible pixels.

## Validation and scope

The hook tests cover all 108 scene/speed/ETA/placement profiles in both initialURL
and live showUI, missing/malformed values and exact query separators. Command
worker tests cover option-only updates without STOP, invalid-profile rejection,
existing bounded retries, in-flight serialization and session lifecycle. GEM tests
exercise all eight new actions, independent persistence while a worker runs,
identity refusal and cleanup after failure. The full host runtime suite uses
ASAN/UBSAN; all native QNX stages are rebuilt in the home Docker environment.
Reports: private/releases/r8-menu20-cluster-options-build.

Geometry, rgSafeArea, renderer, transport, decoder, supervision and firewall policy
are unchanged. No new listener or iAP2 metadata bridge. No vehicle validation of
these options has been performed. SD installation status is reported separately.
