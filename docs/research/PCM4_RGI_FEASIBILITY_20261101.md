# PCM4 native route guidance and speed limits — offline feasibility

2026-11-01. Saved MU1476 firmware plus pinned upstream sources. This is research;
no listener, phone announcement, firmware modification, SD update or vehicle test
was performed for this investigation. The cluster-view release remains the latest
SD candidate. Reproduce the assertions with `python3 tools/audit_pcm4_rgi.py`
after producing the inspection reports saved with this analysis.

## Findings

Native turn-by-turn guidance has a concrete porting path: advertise iAP2 Route
Guidance on the existing phone connection, receive structured navigation data,
and bridge it to the factory Porsche BAP navigation service. A new TCP port
advertised to CarPlay is not the negotiation used by the examined Audi projects.
A loopback socket can serve as internal native-to-Java IPC after reception.

Apple's public architecture distinguishes iAP2 metadata, which the vehicle draws
in its own UI, from the H.264 cluster stream, which the iPhone draws. Apple also
documents speed-limit signs in navigation video. These statements do not establish
a numeric speed-limit export to the vehicle.

- Apple WWDC23, cluster/HUD and speed signs: https://developer.apple.com/videos/play/wwdc2023/10150/
- Apple WWDC19, vehicle-rendered metadata and video: https://developer.apple.com/videos/play/wwdc2019/252/

## Two independent features

| Goal | Path | Evidence / limitation |
| --- | --- | --- |
| Turn arrow, distance, street, ETA | iAP2 RGI -> parser/state -> factory BAP service | Confirmed matching classes and calls in MU1476; integration and vehicle presentation not yet tested. |
| Apple Maps speed-limit sign inside our map | Request the video scene's `showSpeedLimit=yes` policy | Apple documents signs in video; upstream research decoded this URL policy. Exact phone, data availability and 448-circle placement need a separate visual test. No setting applied here. |
| Numeric Apple Maps speed limit forwarded to a native cluster sign | Requires an actual phone-to-vehicle numeric field | Not established in the checked sources. Do not invent a TLV or use road-object detection in the wrong direction. |
| PCM's own map/camera limit | Porsche traffic-regulation/model path | Native speed-limit objects and trip model traced; this is a different data source, not Apple Maps. Native cluster sign transport/rendering remains unproven. |

The speed-limit investigation in luka-dev's project found no numeric field in
its checked RGI schemas/iOS paths; it is a bounded reverse-engineering result,
not proof that every private Apple interface lacks one. Its road-object channel
carries detections from car to phone. Its URL parser finding is not an on-car
rendering result. OCR would require a separate decoded-frame path and accuracy
validation; it is not a recommended substitute for a verified metadata feed.

https://github.com/luka-dev/mib2q-carplay-rgi/blob/main/docs/cluster-and-rgi/CARPLAY_SPEED_LIMIT.md
Pinned source: df73e061a29c4d996550716987f42a9243daa09a.

## Announcement and subscription

Examined MHI2 implementation:
https://github.com/edzenis/mib2high-carplay-altscreen-rgi
Pinned source: bfea86859a5bdaed3c29a16f03fc7ba87ef4a19e.
Its Q7 K2161 RGI v1.1 reports car-tested HUD maneuvers/distances, route end and
wireless recovery. Its lane path was implemented but not encountered during
that vehicle test. These are upstream claims for its tested platform.

Its source performs three separate actions:

1. Configure iAP2 message directions: accessory sends 0x5200/0x5203; receives
   0x5201/0x5202/0x5204. The IDs are message types, not network ports.
2. Include a Route Guidance Display Component in iAP2 Identification parameter
   0x001e (the examined source uses component ID 0x0010). Its hook adds this
   through the existing location/GPS identification builder.
3. Send a component-qualified 0x5200 StartRouteGuidanceUpdates subscription with
   supported feature TLVs. Observe 0x5201 route state, 0x5202 maneuvers and
   0x5204 lanes. 0x5203 is the accessory's STOP request, not a phone route-end
   notification; decode route state/end correctly.

The stock MHI2 driver also needs the route-guidance group enabled in its message
table. Merely opening a socket, adding an AirPlay /info property, or sending
showUI does not implement these requirements. EAP protocol strings are not
interchangeable with the RGI capability component.

## Saved Porsche driver evidence

Image: private/firmware/mu1476-aio/MMX2/app/50/default/app.img.
Extracted file: armle/lib/dll/ipod-drvr-iap2.so.
SHA256: 7b9a1a6beef7bc893bb5a824486f4ad5fc34912a0b894a6d24d171ab324a8cb7.

Read from the ELF loader tables, not inferred from strings alone:

| Export | MU1476 virtual address, relative to library base |
| --- | --- |
| iap2_ctrl_msg_table | 0x000acfd0 |
| ident_info_funcs | 0x000a9c40 |
| iap2_msg | 0x0000f4c8 |
| link_handle_iap2pkt | 0x00012e00 |
| link_send_message | 0x0001165c |
| link_send_raw_message | 0x000113a8 |

The group table's entries are 12-byte records in this inspected layout.
Group 0x50 resolves to Now Playing, with known start/update names and direction
flags 1/2; group 0x68 resolves to Human Interface Device. These anchors validate
the table interpretation. Group 0x52 at 0x000ad3a8 is exactly three zero words:
name=0, messages=0, count=0. Stock route-guidance parsing is absent from that
group. The audit does not modify it.

The Audi K2161 source instead expects table 0x000ab050 and different send/identify
hook locations. The complete driver ABI/call-site port remains to be established.
These addresses are analysis facts, not instructions to patch memory.

The extracted libiap2client.so.1 exports iap2_raw_msg_send, but its availability
does not establish a safe receive subscription or complete ABI. There is no
verified simple external raw-RGI subscription API in this investigation.

The saved 2MiB efs-system image contains an identifiable iap2.cfg text extent,
including Porsche accessory identity, location capability, and EAP strings. The
saved iap2-config-contiguous-fragment.txt is 5848 contiguous ASCII bytes ending
mid-comment at a filesystem record boundary. It is deliberately NOT called a
complete extraction or used to build a replacement config. No [ident]/sendmsgs/
recvmsgs was found in that fragment; the full active configuration is still
needed before proposing exact changes. A partial text search cannot prove which
configuration the live unit uses.

A separate saved launcher text extent invokes stock mm-ipod with
`-d iap2,config=/etc/mm/iap2.cfg,...`. The existing video hook is loaded into
dio_manager, so this is a different process integration point. MHI2Q's
smartphone_integrator/dio_manager.json procedure is not a drop-in Porsche MHI2
procedure. A future approach could provide a complete copied custom config
under /mnt/app and point a process-specific launcher to it, instead of editing
the system partition. That option needs complete config and launcher analysis.

## How the PCM sends native guidance

Saved JXE SHA256:
1eccb000da3ef57e35dec0d59e4b0be5df375b20b41457fcd53f9bca75307a88.
The bounded J9 reader validated the class directory and decoded all selected
method bodies with no class errors. Method offsets below are within rom.classes.

Normal path found in code:

```
PCM native navigation
  -> CombiBAPListener / Porsche PCore subclass
  -> CombiBAPServiceNavi
  -> AppConnectorNavi
  -> generated navsd BAP serializers and function synchronization
  -> BAPRequestHandlerImpl (factory dispatcher jobs)
  -> DSIBAPController -> org.dsi.ifc.bap.DSIBAP
  -> factory BAP transport -> cluster
```

ServiceManagerNavi.registerServices explicitly registers AppConnectorNavi as
`de.audi.atip.interapp.combi.bap.navi.CombiBAPServiceNavi`. No direct CAN-frame
writer is required at this bridge boundary. The physical bus/cluster receiver
is not fully reconstructed by this Java trace.

| Factory API | BAP function ID | AppConnectorNavi method ROM offset |
| --- | --- | --- |
| updateRGStatus | 0x11 / 17 | 0xdee5e8 |
| updateDistanceToNextManeuver | 0x12 / 18 | 0xdee69c |
| updateCurrentPositionInfo | 0x13 / 19 | 0xdee748 |
| updateTurnToInfo | 0x14 / 20 | 0xdee788 |
| updateDistanceToDestination | 0x15 / 21 | 0xdee7d0 |
| updateTimeToDestination | 0x16 / 22 | 0xdee860 |
| updateManeuverDescriptor | 0x17 / 23 | 0xdee9fc |
| updateLaneGuidance | 0x18 / 24 | 0xdeecac |
| updateActiveRGType | 0x27 / 39 | 0xdee65c |
| updateExitView | 0x31 / 49 | 0xdef610 |
| updateManeuverState | 0x37 / 55 | 0xdef8d0 |

The Porsche FunctionListNaviPorsche.initVariantPorsche method at 0xe28eb4
marks maneuver, distance, street and lane functions available in its firmware
branch. That is stronger than generic class presence, but does not prove current
cluster hardware negotiation or visible presentation on this specific 95B.1.

MU1476 interface examples:
- updateDistanceToNextManeuver(IIZI)V
- updateManeuverDescriptor([Lde/audi/atip/interapp/combi/bap/navi/data/CombiBAPNaviManeuverDescriptor;)V
- updateLaneGuidance(Z[Lde/audi/atip/interapp/combi/bap/navi/data/CombiBAPNaviLaneGuidanceData;)V

The examined K2161 Java source imports a different CombiBAPServiceNavi package
and data classes. The parser/state design is reusable, but its JAR must not be
installed unchanged. Use the exact Porsche service and constructor signatures,
unit formatting and function-synchronization behavior. Native maneuver distance
already uses BAPDistanceFormatter; do not assume raw meters or copy another
vehicle's scale without testing.

## Speed-limit path in the Porsche firmware

Static trace:

```
DSITrafficRegulation current sign
  -> TrafficRegulationService.currentTrafficSign
  -> TrafficSignInformation.getHighestPrioritySpeedLimit()
  -> SpeedLimitInfo(speedLimit, speedLimitType, speedUnit)
  -> TrafficRegulationServicePorsche.updateCurrentTrafficSign [0x12bb5b4]
  -> PCoreNavigationTripDataProvider.updateSpeedLimit(IB)V [0x1139b64]
  -> metricsSpeedLimit / TripModelHandler.updateMetricsModel(15)
```

This is a native traffic-regulation/trip-model path. It does not demonstrate
that replacing that model writes the cluster's sign. The examined navigation
BAP service has no updateSpeedLimit method. SpeedLimitComponentPorsche is the
traffic-sign-detection settings UI and is not evidence of a sign-output API.
DSICarKombi.setBCSpeedWarning is an overspeed warning setting, not a road-limit
value; RDKSpeedLimit concerns tire-pressure control and is also unrelated.
The camera/vehicle sign path and exact cluster sign transport remain separate
research targets.

## Proposed helper boundary and validation order

```
iPhone --existing iAP2--> mm-ipod observation/parser
       --loopback IPC--> bounded route state helper / Java adapter
       --factory HMI dispatcher--> Porsche CombiBAPServiceNavi --> BAP --> cluster
```

The loopback endpoint is internal IPC, not an announced CarPlay service. Select
an unused local endpoint only after checking the target; no new port or firewall
rule was implemented here. Keep this route-data path separate from renderer
health so a video reconnect does not invent a route-end event.

1. Validate the complete stock config and MU1476 sender/receive hook ABI offline.
   Preserve factory callbacks and GPS/location behavior. Do not invoke internal
   driver functions from an arbitrary helper thread.
2. Build a disabled, capture-only experiment with bounded counters/logs and no
   BAP writes. Prove accepted identification, subscription and real 0x5201/02/04
   reception. A TCP listener's startup message is not this proof.
3. Replay retained non-sensitive metadata fixtures offline: truncation, malformed
   TLV lengths, future/pre-cached maneuvers, first real maneuver vs START_ROUTE,
   unit conversion, lane event index, route end, reconnect and replacement phone.
4. Verify native formatting and payloads against the Porsche service. Output must
   occur on the factory dispatcher; a socket thread must not write arbitrary
   HMI state. Gate stock navigation writers while owning RGI and restore them
   on release, with session epochs preventing old callbacks from restoring stale
   directions. No indefinite socket wait in OEM callbacks; bounded coalescing
   avoids queue growth. A static unchanged maneuver alone is not a hung stream.
5. Owner clarification: native turn-by-turn instructions appear on a different
   instrument-cluster page from the map. The proposed RGI bridge targets that
   existing native instructions page; the current map-video override remains
   separate. Verify page selection and navigation-source ownership independently.
   Test native guidance while the CarPlay video override is off, then check
   coexistence. Current context900=[60] contains only our video layer. If native
   arrows require another head-unit layer, BAP delivery alone will not make them
   visible; composition needs its own proof. Cluster-drawn BAP UI may be separate,
   but its exact behavior on this car is not established here.
6. Independently request the video's speed-limit sign and inspect clipping/data
   availability. Do not block turn-by-turn work on a nonexistent numeric field.

Offline evidence lives in private/analysis/pcm4-rgi-feasibility-20261101:
feasibility.json, audited ELF exports/table records, J9 method reports, identified
config text fragment, and pinned source URLs with SHA256 download manifest.
