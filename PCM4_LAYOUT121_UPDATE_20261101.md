# PCM4 circular layout test candidate

Revision: r8-menu20-layout121, based on r8-menu20-parity. This changes the phone
descriptor layout; it is not a vehicle-validated readability fix.

- Keep the working 448 x 448 source and full-canvas destination.
- Change physical-size metadata from 200 x 200 to 121 x 121 mm, using the
  owner's supplied value as a provisional assumption, not a measured fact.
- Change the phone safe rectangle from (60,30,348,368) to (74,74,300,300).
  Its corners lie about 11.87 pixels inside an assumed centered radius-224
  circular aperture. The bezel alignment still needs future validation.
- Retain environment overrides for physical dimensions.
- Generate physical dimensions from the JSON profile instead of keeping a
  separate hardcoded value in the hook. Reject invalid dimensions or a safe
  rectangle outside the configured centered circular aperture at generation.
- Retain the parity supervisor, recovery budget, health/performance capture,
  output routing and Stage5 behavior.

## MH2P history findings

The public source configuration was introduced in d433c92 (June 14) and has no
800-pixel CarPlay geometry. The inspected June release configurations do not
provide that geometry either. By packaged build v01081 (7a0fb3e, October 21),
the Macan CarPlay profile advertises widthPixels=800, codecRes=480, physical
209 x 125 mm, native mode and a 448 x 448 render region.

In 63db9b5's Macan fix archive, the safe rectangle changes from
(118,71,564,338) to (18,71,400,338). The 800 width, physical metadata and render
region remain unchanged. 4cd132e's v01092 restores the original safe rectangle.
76600a4's v01093 Apple Maps fix keeps that original rectangle and adds the
separate rgSafeArea=(18,71,400,338). The latest inspected v01105 retains both.

These commits distribute binary release ZIPs; the inspected public history
does not state the author's reason for choosing 800 or document the complete
packaged implementation selecting between the safe rectangles. A wider input
canvas with separate content placement is an inference supported by the
configuration and public renderer, not a recovered design statement.

At the apparent 800 x 480 input geometry, 800/209 and 480/125 both give about
3.83 pixels/mm. A 448-pixel region at that density corresponds to about 117 mm,
roughly 3.3% below the owner's 121 mm value. This makes 121 a plausible test
value; it does not establish either model's measured visible diameter.

History evidence: `private/analysis/pcm5-mh2p-layout/historical-macan-profiles.json`
and `early-historical-configs.json`; public commits:

- https://github.com/fifthBro/mh2p-cluster/commit/7a0fb3e
- https://github.com/fifthBro/mh2p-cluster/commit/63db9b5
- https://github.com/fifthBro/mh2p-cluster/commit/4cd132e
- https://github.com/fifthBro/mh2p-cluster/commit/76600a4

## Validation and installation status

All native targets were rebuilt in the SSH home Docker QNX toolchain. The
updated hook passed the static libc/libsocket import gate. The host regression
suite passed with ASAN/UBSAN, including descriptor geometry, allocation failures,
session handling, renderer watchdog and supervisor recovery/budget tests.
The first sandboxed attempt stopped because local socket binding was denied;
the rerun with socket access passed.

The CarPlay descriptor and circular geometry tests verify the values we send,
not iPhone font sizing or visual clipping. No vehicle test was performed.

The existing SD card remains unchanged and was not ejected. The new SD bundle
is a candidate in the repository root. Future upgrade uses the existing
documented parity upgrade flow with this candidate's matching integration
payload; an installed old hook must be replaced and PCM restarted before the
iPhone can receive the new descriptor. Reconnect CarPlay after that restart.
