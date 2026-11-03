# CarPlay auxiliary stream limitations versus menu19

Research date: 2026-10-31. Read-only investigation; no source, release or SD payload changes.

## Finding

Menu19 did not accept a phone video TCP connection. There is no evidence it
reached a frame-size, frame-rate, decoder or decryption limit. A newly found
Audi vehicle report makes the vehicle firewall a priority diagnostic, alongside
serialized SETUP response correctness and incoming UI control handling.

The full Apple accessory specification was not available in this research.
Apple public talks establish architecture and app/display requirements;
community implementation and binary research establish narrower, version- and
vehicle-specific findings. These are not interchangeable evidence.

## Actual menu19 evidence

Returned log:
`private/vehicle-diagnostics/20261031-menu19-returned-during-menu20/logs/19700101-000130-2936959-enabled-collection/pcm4-hook.log`

- 48.206: all five hooks initialized.
- 50.597: advertised 448x448.
- 50.677: phone requested one type111 stream; listener used TCP65502.
- 50.678: stream111-ready and awaiting phone.
- 50.759: SHOW completion status0.
- 55.771: KEYFRAME completion status0, about5seconds after dispatch.
- No phone-connected, codec or source-video event.
- 71.559 and75.846: teardown callbacks;76.018 receiver ended stopped with zero AUs.

These logs establish local listener/setup progress, not that the phone received
the intended serialized response or attempted a connection. Successful command
completion does not prove video delivery or presentation. Menu19 already had a
cancellable indefinite accept wait and10second KEYFRAME deadline; the old
accept cutoff and1.5second KEYFRAME timeout do not explain this returned run.

## Limits and relevance

| Requirement or limitation | Evidence | Menu19 assessment |
| --- | --- | --- |
| Auxiliary content selection | Apple describes separate cluster H.264 streams carrying selected navigation content. Navigation apps must implement cluster scene support. | Do not expect a full main-screen mirror or arbitrary apps. Tested app/iOS version and provider state were not recorded sufficiently to rule this out. |
| Geometry and safe areas | Apple requires safe area inside view area; declares physical size and pixel resolution. | 448x448 with safe rectangle60,30,348,368 is internally contained. No public source found here establishes a448x448 prohibition. Missing physical dimensions and policy metadata remain compatibility questions, not proven causes. |
| Feature negotiation and URL roles | Harman sender research separates accepted SETUP altScreen from /info advertisement; available UI URLs depend on provider, session and receiver intersection. | Phone requested111, so initial discovery progressed. Generic-only URL advertisement and unobserved stock suggestUI handling remain possible gaps. This does not prove complete setup or presentation acceptance. |
| Network reachability | Audi A4 MU0678 report directly observed pf blocking6031; using allowed unused6000 yielded connected video. Separate Q7 MU1438 report works on7001 with dual-stack. |65502 may be blocked by Porsche policy. No saved active pf rules or packet capture were found in this investigation. This is a strong symptom-matching hypothesis, not a confirmed diagnosis. |
| FPS and bandwidth | MHI2Q sender research finds maxFPS is a ceiling, with application, network, thermal and queue policies affecting actual cadence. | Could matter after connection. Does not explain the currently observed absence of accepted TCP/video by itself. Advertising30 does not guarantee30 delivered frames. |
| Transport lifecycle | Harman research separates111 topology from navigation-provider state changes. | Menu19 stopped auxiliary reception on main teardown; a real divergence that can interrupt it. It does not alone explain why no earlier phone connection arrived. |
| Local message/config limits | Local menu19 adapter capped bodies512000bytes and parsed codec configuration more strictly than imported Audi core. | Potential later rejection; not reached in this trace. These are implementation limits, not established Apple protocol maxima. |

## Correction concerning ports and menu20

TCP65502 is not invalid merely because it is high. No public Apple requirement
for6031 was found. Crucially, the A4 report specifically says6031 was blocked.
The current menu20 package chooses6031 for pinned-source parity; that does not
establish Porsche reachability and must not be described as a validated network
fix. Neither6000 nor7001 should be copied blindly: verify active Porsche rules,
address family, existing listeners and conflicts first. Leave the firewall
unchanged while collecting this evidence.

Menu20 addresses control observability, role/metadata, lifecycle, queue and
configuration differences. Its nominal200x200mm metadata is not a measured
Porsche panel size. No menu20 on-car result is available in this investigation.

## Next validations

1. Collect active firewall status/rules and network interfaces on the PCM,
   with both address families considered. Read-only commands must be checked
   against the target's installed utilities before execution.
2. Record existing TCP listeners and compare the advertised auxiliary dataPort
   with permitted, unused inbound ports on the actual CarPlay interface.
3. Capture the final outbound SETUP response fields (type,dataPort,display/stream
   identity) without logging session keys, plus incoming suggestUI/modes results.
4. Observe phone TCP attempts: no SYN, dropped/rejected SYN, connected socket,
   and first payload distinguish policy/control, routing/firewall, and video
   parsing failures. A local loopback test cannot validate phone reachability.
5. Establish phone/iOS/app versions and use supported navigation with an active
   route for a controlled comparison. Only after connection measure codec/AU
   sizes, actual FPS, IDR recovery, decode and display takeover.

## Sources

- Apple, [Advances in CarPlay Systems, WWDC19](https://developer.apple.com/videos/play/wwdc2019/252/): selected cluster video content, physical/pixel dimensions, safe/view areas.
- Apple, [Get more mileage out of your app with CarPlay, WWDC22](https://developer.apple.com/videos/play/wwdc2022/10016/): navigation app cluster scenes and lifecycle.
- Apple, [Optimize CarPlay for vehicle systems, WWDC23](https://developer.apple.com/videos/play/wwdc2023/10150/): cluster navigation UI versus iAP2 metadata and display appearance.
- joeyQuery, [Audi A4 MU0678 actual vehicle report](https://github.com/harman-f/mhi2_altscreen_carplay/discussions/6): firewall blocked6031;6000 connected and decoded. Vehicle-specific first-hand report.
- ganm-afk, [Audi Q7 MU1438 actual vehicle report](https://github.com/aberbic/Audi-MHI2-Virtual-Cockpit-Altscreen-CarPlay-AndroidAuto/issues/5):7001 dual-stack works; command status0 can coexist with compass. Vehicle-specific first-hand report.
- harman-f, [iOS sender lifecycle research](https://github.com/harman-f/mhi2_altscreen_carplay/blob/main/docs/research/IOS27_SENDER_LIFECYCLE.md): binary research tied to identified iOS builds; not an Apple public specification.
- luka-dev, [AltScreen frame rate investigation](https://github.com/luka-dev/mib2q-carplay-rgi/blob/main/docs/altscreen-and-video/ALTSCREEN_FRAME_RATE.md): distinguishes static findings, laboratory phone results and unverified physical vehicle outcomes.
