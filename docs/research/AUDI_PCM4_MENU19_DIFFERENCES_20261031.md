# Remaining Audi / PCM4 differences after menu19

Read-only comparison of menu19's exact source inventory (hashes verified) with
saved Audi source at d5b51417185fa0afefe726fa2df82815693723fd. This supersedes
older comparison reports describing early SETUP capabilities, control-core
reuse, logging, page cloning or dual-stack listening as still missing. They
have been added. The pinned source contains multiple profiles and optional
experiments; it has not been matched to the binary on the known-working Audi.
No code or SD changes were made in this review.

## Functional gaps, ordered by diagnostic importance

1. **Incoming control / suggestUI handling.** Audi hooks both SessionControl and
   PlatformControl. For suggestUI, after stock handling, it returns success
   when its private111 control session is active even if stock does not handle
   the request. It does not automatically show every suggested URL. Porsche
   has neither inbound control hook, so stock owns those results. Outbound
   showUI success in menu18 does not prove inbound suggestUI acceptance. This
   could affect negotiation or later ownership; current logs cannot establish
   the Porsche stock result because that boundary is not instrumented.
   Audi also records modesChanged and can schedule optional turn/suggestion
   keyframe policy. That policy is marker-gated, not a required unconditional
   behavior to copy.

2. **Teardown ownership.** Audi preserves private111 transport/control on a
  110-only teardown, stopping it on explicit111 or NULL whole-session teardown.
   Porsche stops its auxiliary receiver, cancels control and clears its captured
   key/session on main-stream teardown too. It also treats a request with no
   streams as full, whereas the pinned Audi branch uses NULL for full-session.
   This could drop the cluster on a main-screen transition. Audi's source calls
   this decoupling a lifecycle probe; preserving a truly dead session is not
   safe to assume portable. Porsche needs its own target traces and bounded
   session-lifetime tests before importing this behavior.
   Audi also attempts bounded stopUI handoff before ending control; Porsche
   requests STOP on aux-only teardown but cancels directly on full/main end.

3. **Video queue / slow renderer.** Audi has an alt111 video queue, generation
   tickets and a separate nonblocking output worker. Porsche's receive thread
   reads/decrypts and forwards128-byte Screen messages to its separate renderer
   process directly. A slow loopback consumer can hold a transfer for up to10s
   and delay further phone input. Consumer reconnect/config replay and IDR
   requests are present, but the Audi video-queue module is not reused.
   Consumer-primed currently means codec bytes were forwarded, not verified
   decoder acceptance; source IDR observation is not hardware decode feedback.

4. **Advertised navigation/profile metadata.** Audi advertises generic, map and
   instructioncard URL roles; Porsche advertises only the generic role and uses
   a fixed showUI URL. Audi supplies physical millimeter dimensions and explicit
   CFBoolean view-area policies; Porsche omits millimeter dimensions unless
   configured and omits those boolean keys. Audi's geometry branch can expose
   three view areas; Porsche exposes one. Provider/layout selection could differ.
   The phone did request111 on menu18, so these fields did not prevent that
   observed selection; they could still matter later. Copying Audi dimensions
   or unsupported roles blindly would not validate the Porsche profile.

5. **Message limits.** Audi's outer Screen reader permits8MiB bodies; both
   Porsche hook and runtime cap bodies at512,000bytes and cache codec config
   separately at8192bytes. Oversized messages are rejected. There is no captured
   video yet to show whether this limit is adequate for448x448. The outer Audi
   reader limit is not a claim that every internal queue accepts an8MiB AU.

## Deliberate port and safety differences

- **Display path:** Porsche NvSS output0,448x448,layer60; terminal1 maps to HMI
  display4/context900. Audi uses its own output/profile/classes, commonly
  output1/1440x540 in this pinned branch. Porsche's Stage2 pattern and stock
  restoration were physically observed; copying Audi routing would undo that.
- **Key capture / hook sites:** Porsche hooks the successful stock security
  setter and binds its key to a retained session. Audi captures key material
  through CBC interposition with a stock-caller guard and hooks control seams.
  Porsche security/setup/start callbacks ran on-car, but live auxiliary decryption
  is still unproved. Matching symbol names do not prove identical function ABI.
- **Loader / patch guards:** Porsche scopes resolution to already-loaded,
  hash-verified AirPlay and checks five exact offsets/instruction pairs. Private
  page cloning is now present in both. Porsche rolls back partial installation
  and terminates if RX restoration fails; Audi logs that RX failure and continues.
  Process termination is a fatal failure response, not immunity from PCM restart.
- **Features array:** Audi replaces enabledFeatures with altScreen/viewAreas;
  Porsche preserves stock entries and appends them. Both now advertise these
  capabilities on successful initial SETUP before waiting for111.
- **Command timing:** Same byte-identical Audi control/resync cores. Porsche's
  adapter now gives KEYFRAME10s after measured5--7.5s callbacks; other commands
  retain1.5s. Audi core default is1.5s. Three attempts and stale-token checks remain.
- **Phone port:** Audi defaults to6031 with configurable ephemeral fallback;
  Porsche binds an ephemeral port and returns its actual value. Both now try
  IPv6 dual-stack and support IPv4, and keep waiting until cancellation.
- **HMI readiness:** Different OEM classes/patch points. Porsche uses strict
  generation/frame marker parsing, freshness and stock-page priority; Audi's
  bridge/heartbeat policy differs. Pattern routing is proven, but live Java
  takeover following actual phone decode is not yet proven on Porsche.

## Vehicle evidence boundary

Menu18 proved all hooks installed, matching installed identities,111 selection
and SHOW completion. It never accepted a phone video connection. Menu19 fixes
transport/wait/deadline differences and passed host/QNX-build gates; it has not
returned an on-car result yet. Neither later metadata nor decoder/recovery gaps
can be claimed as the cause of a failure that has not reached those boundaries.

Prioritize inbound suggestUI observability/contract and lifecycle teardown
validation, followed by bounded video queue and real stream-size/recovery tests.
Keep Porsche routing and hardware geometry separate from transferable protocol
behavior. No additional unreviewed control hooks were added to the menu19 card.
