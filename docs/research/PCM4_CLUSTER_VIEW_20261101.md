# PCM4 cluster content selection — 2026-11-01

Candidate: r8-menu20-cluster-view. This extends the frame-deadline candidate;
its timeout, reconnection grace, shell supervision and launch budget are retained.

## What other vehicles do

| Implementation | Documented behavior | What this establishes |
| --- | --- | --- |
| BMW, July 2020 software release | Apple Maps turn-by-turn guidance and driving information in cluster/HUD | Maneuver guidance is a normal factory use; this does not establish a particular video URL or combined card layout. |
| Polestar 2, 2024 manual | CarPlay map/guidance in the driver display during active directions; starting CarPlay navigation ends native navigation | A cluster map is also a normal factory use; the manual does not specify exact map/card placement. |
| Audi MHI2Q community AltScreen project | GEM cluster-layout presets saved in cluster_ui.url, delivered through showUI | A relevant MIB retrofit precedent for a saved URL and GEM control, on another platform. |
| BYD Tang, DiPlay contributor experiment | Map-only, instruction-card-only and combined content; live showUI plus forceKeyFrame; reported subsecond switch on the tested lab build | Direct precedent for the three choices and live command sequence; not proof on Porsche MU1476. |

Primary sources:
- BMW release notes, p3: https://www.bmwusa.com/content/dam/bmw/marketUS/common/connected-drive/pdf/ReleaseNotes_2007_US.pdf
- Polestar manual: https://www.polestar.com/uk/manual/polestar-2/2024/article/7f3e1a96dc67bf66c0a801515bd4ba35
- Audi community implementation: https://github.com/Allemon/mib2-carplay-rgi-altscreen/blob/main/docs/input/steering-wheel.md
- BYD community implementation and contributor observations: https://github.com/shihabal3amri/DiPlay/blob/main/docs/BYD_NAVIGATION.md#carplay-map-on-the-instrument-cluster-experimental
- Apple architecture: https://developer.apple.com/videos/play/wwdc2019/252/

Apple describes separate map and maneuver-card streams, vehicle-selected content,
and native rendering of iAP2 route metadata. It does not mandate a turn card in
every map stream. Native metadata/arrows must not be confused with Apple's card
painted into video. This PCM4 candidate uses one existing video stream; it does
not add native route-guidance metadata integration or a second decoder.

Recommendation (our judgment): keep the existing combined default initially.
Compare all three while stationary with an active Apple Maps route. Map-only
frees map space but removes the streamed maneuver card. Card-only prioritizes
the next instruction without a map. We cannot place the streamed card ourselves;
the iPhone renders it within its layout/safe-area rules. No claim of larger text
or correct clipping until the actual round screen has been inspected.

## GEM actions

PCM4_tests -> PCM4_Cluster_View:

1. Cluster view - MAP + TURN CARD (default)
2. Cluster view - MAP ONLY
3. Cluster view - INSTRUCTION CARD ONLY
4. STATUS / last action result

URLs, respectively:
- maps:/car/instrumentcluster
- maps:/car/instrumentcluster/map
- maps:/car/instrumentcluster/instructioncard

The one-time binary upgrade requires the normal matched Stage5 restore/reinstall
procedure and PCM restart. A running older hook cannot gain live switching just
by replacing files on SD. Stop automatic mode, restart PCM, restore using the
saved installed-release recovery backup, then install/probe/enable the new
matched package and restore Stage5 automatic startup through the existing menus.
Preserve the original recovery backups. No new vehicle test is claimed.

After that upgrade, choose any of the three actions while the renderer is
running. No renderer stop, PCM restart, reinstall or phone replug is requested
for an ordinary selection. If the iPhone is disconnected or integration is
disabled, the setting is saved for the next enabled session; it does not enable
projection on its own. Saving a value is not proof of phone acceptance or visible
pixels. Check the actual image, ideally with active Apple Maps directions.

## Runtime and failure handling

The existing serialized GEM action checks installed release hashes, temporarily
remounts /mnt/app read-write, atomically replaces the small cluster-view setting,
then flushes/remounts read-only, including failure cleanup. This is an explicit
operator write, not continuous flash logging. The setting is mutable user data,
outside binary identity manifests, and persists across reboots. Restore disables
and removes the integration; its inactive setting may remain for reinstall.

The existing command worker reads at most 32 bytes every 500ms, outside the
lifecycle mutex. Missing, unreadable or invalid values use the combined default.
Only the three fixed URLs are accepted; arbitrary URL injection is not exposed.

A changed selection waits for any active command to complete or reach its bounded
timeout. It requests SHOW on the same retained session/UUID with the new URL,
then the Audi core schedules KEYFRAME after SHOW succeeds. It does not issue STOP
for a normal view change. Current command callback tokens, session references,
cancellation, disable checks, retries and stale-callback rejection remain active.
The upstream Audi control source is unchanged; adapter state refreshes SHOW once
per changed selection. If a pre-existing explicit reacquire is already under way,
that existing STOP/SHOW sequence completes normally.

Rapid choices coalesce to the most recently polled setting. Identical choices do
not continually resend SHOW or clear failures. Failed delivery has the existing
three-attempt bound; it does not restart the phone/renderer indefinitely. After
exhaustion choose a different view then return, or reconnect normally. A new
session uses the persisted URL in /info and the subsequent SHOW.

Source health exposes cluster_layout_desired, cluster_layout_sent and
cluster_layout_acknowledged: 0 combined, 1 map, 2 card, 3 unknown/no acknowledged
session. These are command acknowledgement diagnostics, not display proof. A
previous acknowledgement can remain while a newer selection is pending/failed;
compare all three fields and command errors, and use their timestamp/freshness.

Screen geometry is unchanged: 448x448, owner-provided provisional 121x121mm,
safe area (74,74,300,300), no rgSafeArea. No new supervisor, listener or port.

## Validation

Host tests cover all three initial/live URLs, missing/invalid settings, live
SHOW/keyframe without STOP, waiting behind an in-flight keyframe, bounded delivery
failure, disable and replacement sessions, persistent GEM writes while a worker
is active, identity refusal, and read-only cleanup on failure. The complete
renderer/transport/shell regression suite, projection tests, GEM tests, installer
suite, rebuilt QNX stages and saved-firmware static import gates are recorded in
private/releases/r8-menu20-cluster-view-build. QNX compilation/static checks and
host simulations do not establish on-PCM execution or screen layout.
