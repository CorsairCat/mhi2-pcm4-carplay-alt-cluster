# Apple Maps layout review

Evidence: IMG_8553.jpg, supplied by the owner, showing Apple Maps during
navigation on the circular Porsche cluster. Review only: no binaries, installed
files or SD payloads were changed. The SD remains mounted.

## What the photo establishes

The video reaches the intended display. The picture alone cannot establish
physical text height, aspect-ratio accuracy or complete instruction content:
the photo is oblique, the lower-right area is obstructed and no full navigation
sentence is legible. The navigation/upper panel and lower-left speed panel sit
close to the visible boundary. The owner separately reports small characters.
This is a layout/readability concern, not evidence of renderer failure.

## Current actual advertisement

The compiled hook uses a448×448 canvas, a full-canvas renderer destination and
one safe rectangle at x60,y30,width348,height368. It also advertises nominal
physical width200mm and height200mm unless overridden by environment. These are
guessed metadata, not measurements of this cluster.

The JSON profile's physical dimensions are null and its prose says omitted;
that is stale documentation. The actual hook sends200×200, and its existing
host test explicitly asserts widthPhysical=200. The executable source, rather
than that prose, determines current behavior. No metadata was changed in this
review because a measured replacement is not yet available.

## Geometry finding

The safe rectangle came from Porsche's stock navigation layout. It has not been
validated as a guaranteed fully visible rectangle for phone-generated overlays.

For a nominal448px-diameter circle centered at224,224, its radius is224px.
The current safe rectangle's top-left corner60,30 is about254px from center,
and the other corners also extend outside the nominal circle. Thus the current
safe rectangle cannot guarantee all rectangular corner UI is visible within
that circular aperture. Actual masking/offsets still need calibration; the
photograph does not measure those accurately.

A centered square inside that nominal circle can be at most about316px wide.
A conservative first layout candidate would be300×300 at74,74, leaving margin
inside the nominal aperture. This is a proposed candidate, not a measured or
installed correction. The map background can still occupy the whole448×448
canvas; only essential UI placement would be constrained inward.

## Text size finding

Apple Maps draws the glyphs into the video. Our NvSS renderer receives compressed
video and has no independent Apple Maps font-size control. Enlarging/cropping
that complete video would also enlarge the map and move panels off-screen.

Apple documents display physical dimensions/resolution and safe/view areas as
inputs to vehicle integration. Its visual integration guidance distinguishes
physical/readable UI size from safe placement. The arbitrary200×200mm value is
therefore a plausible scale-related contributor, but this photo does not prove
it caused the small text or establish a correct replacement value.

Treat two adjustments separately:

1. Calibrate a safe rectangle inside the visible aperture to prevent clipping.
2. Use measured visible panel dimensions and supported scale/density behavior
   to make phone-generated text readable. A smaller safe rectangle alone does
   not guarantee larger text.

Keep the verified output route,448×448 transport and full-canvas destination
while evaluating descriptor changes. Audi's wide rectangular physical geometry
and safe areas are not suitable replacement values for a circular Porsche
screen. Do not choose lower decode resolution or generic video zoom merely to
make characters larger.

## Later validation

No car test is requested today. For a future layout candidate, compare the same
navigation instruction at a fixed viewing position, checking full maneuver text,
distance, speed information and panels at all boundaries. A visible screen
diameter measurement in millimetres is needed to replace guessed physical size;
a straight-on photograph can help assess clipping but cannot supply that scale
without a known reference. Static geometry assertions and descriptor tests can
be completed offline, but actual Apple Maps typography needs a future phone/car
comparison. Current recovery package remains unchanged.

Sources:
- https://developer.apple.com/videos/play/wwdc2019/252/
- https://developer.apple.com/videos/play/wwdc2023/10150/
- native/pcm4_airplay_hook.c (safe_area, info_hook and physical_w/physical_h)
- native/pcm4_profile.h (canvas and safe rectangle)
- tests/test_pcm4_hook.c (actual physical-size assertion)


## Recalculation using owner-supplied121×121mm size

The owner supplied the full display size as121×121mm. Treat this as the visible
circular aperture's diameter, centered in the448×448 raster. Pixel density is
448/121=3.70248pixels/mm (approximately94.04ppi).

The maximum-area centered axis-aligned rectangle inside a circle is a square:
side=diameter/sqrt(2). Here that is316.7838pixels or85.5599mm. A centered integer
316×316 square starts at66,66, but its corners have only0.5543pixels/0.1497mm
radial clearance. That leaves almost no allowance for bezel or alignment error.

Recommended first candidate:

- Physical display metadata:121×121mm.
- Video/view area:448×448pixels, origin0,0; full-canvas destination retained.
- Essential-UI safe area:300×300pixels, origin74,74.
- Safe area's physical size:81.0268×81.0268mm.
- Safe origin:19.9866mm from the canvas top and left.
- Each safe corner is212.1320pixels from center, inside the224pixel radius.
- Corner radial clearance:11.8680pixels=3.2054mm.

The74pixel top/left inset is not the corner clearance; circular geometry makes
the corner clearance much smaller. Background map video still fills the full
circle. This square maximizes symmetry and leaves a useful initial margin;
a non-square safe rectangle can also fit provided w²+h² is no greater than the
usable diameter squared, with appropriate centering and clearance.

The current safe rectangle60,30,348,368 fails the nominal-circle corner test:
its farthest corner is267.3799pixels from center, outside the224pixel radius.
The new candidate corrects this geometric mismatch. Actual typography still
requires future Apple Maps validation; changing200mm metadata to121mm does not
establish an exact font-size multiplier. This recalculation does not modify the
compiled hook, release archives or SD payload.


##95B.1 published-size cross-check:121mm diameter is unverified

Porsche's2015 Macan price list and2014 Macan brochure specify a4.8-inch colour
instrument display. This is not an explicit visible-circle diameter measurement.
Minitools' own SEI-DISP165 listing, covering Macan95B from2014, gives overall
replacement-module dimensions91.5×97mm. Those are not active-aperture dimensions,
but they conflict with treating121×121mm as this module's visible screen size.

4.8in converts to121.92mm. That conversion alone does not establish width and
height. IF4.8in describes a square panel's diagonal, its side would be86.21mm;
this is a conditional geometric inference, not a verified active diameter.
Do not substitute86mm as measured metadata on this evidence alone.

The earlier121mm calculations above are conditional on the supplied dimension.
The physical-size value and3.21mm corner clearance are not validated for95B.1.
The300×300 safe rectangle at74,74 is still a valid centered-circle pixel candidate
for a448×448 raster, independent of physical millimetres. Actual visible mask
centering and coverage remain unmeasured. No binary or SD layout update was made.

Primary-authored sources:
- Porsche2015 Macan price list: https://www.porsche.com/filestore/download/multimedia/en/macanpricelist/default/0db5726b-73fa-11e5-b99f-0019999cd470/MacanPricelist%C2%AE.pdf
- Porsche2014 brochure (archived copy): https://australiancar.reviews/_pdfs/Porsche_Macan_2014_Brochure_201401.pdf
- Minitools supplier's own module specification: https://store.minitools.com/en/sei-disp165-display-for-porsche-911-boxster-cayman-macan-instrument-clusters.html


## Subsequent layout candidate update

The workspace now uses provisional 121 x 121 mm metadata and safe rectangle
(74,74,300,300), retaining the 448 x 448 canvas. Earlier descriptions in this
report record the pre-change state. See PCM4_LAYOUT121_UPDATE_20261101.md for
the compiled r8-menu20-layout121 candidate, recovered October commit history
and validation limits. The existing SD card was not changed or ejected.
