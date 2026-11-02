# Macan PCM4 versus PCM5/MH2P layout investigation

Research date: 2026-11-01. This is a source/configuration comparison, not an
on-vehicle measurement. No executable, SD-card payload or installed setting was
changed during this investigation.

## Reference and reproducibility

The Porsche PCM5 project calls its platform MH2P. MH2Q/MHI2Q is not the platform
name used by this reference:

- https://github.com/fifthBro/mh2p-cluster
- Pinned source commit: c73765097e20d2b38ee158e5106a475f58464107
- Packaged build: ClusterIntegration_v01105_main_a84e5f08_obf_prov.zip
- ZIP SHA256: b71cdd7affdfeae81f75b89013476cacb656c33cc5a1da536d49d46ffd08104a

Downloaded source, archive and extracted configuration are retained under
`private/analysis/pcm5-mh2p-layout/`. The normalized packaged Macan profile is
`macan-package-profile.json`; its vehicle key is `4_1`. Vendor code was not run.

## Configured geometry

| Property | Our PCM4 hook/runtime | Packaged PCM5 Macan profile |
| --- | --- | --- |
| CarPlay input | 448 x 448 | widthPixels=800, codecRes=480 |
| Physical-size metadata | 200 x 200 mm | 209 x 125 mm |
| Main safe rectangle (x,y,w,h) | 60,30,348,368 | 118,71,564,338 |
| Additional rgSafeArea | None in our current descriptor | 18,71,400,338 |
| Render region | 448 x 448 | 448 x 448 |
| Render placement | PCM4 output 0, layer 60, context 900 | renderOffsetX=-96, renderOffsetY=0 |
| Render mode | Full-canvas destination | native |

The PCM5 package does not explicitly supply heightPixels in this profile, so
800-wide, 480-class input is the directly established configuration. Its
209:125 physical metadata ratio is approximately the input aspect ratio, but
these values do not independently establish the LCD's physical dimensions.

The package also has separate Android Auto settings: DPI 170, stretch mode,
insets top 60/left 80/bottom 40/right 80, and the same 448 x 448 render region.
That DPI setting is not a demonstrated CarPlay font-size control.

## What the public renderer establishes

`src/cluster.c` describes the Macan display surface as approximately 540 x 480.
This is a source comment, not a measured native panel specification. The
renderer queries QNX display dimensions at startup using displayable ID 33.

Its calibration mode draws concentric colored inset rectangles and tick marks
to identify the region that remains visible behind the bezel. This is useful
evidence that a nominal framebuffer rectangle alone is insufficient to select
content insets for the circular cluster.

The public renderer's native mode uses centered 1:1 placement/cropping when
the input exceeds the destination. However, the packaged configuration has
fields absent from the inspected public sources, including rgSafeArea and
renderW. Accordingly, this review does not claim to have verified the complete
packaged binary's safe-area selection or coordinate transformations. In
particular, rgSafeArea's exact activation conditions remain unverified.

Pinned renderer:
https://github.com/fifthBro/mh2p-cluster/blob/c73765097e20d2b38ee158e5106a475f58464107/src/cluster.c

Inspected package:
https://github.com/fifthBro/mh2p-cluster/blob/c73765097e20d2b38ee158e5106a475f58464107/builds/ClusterIntegration_v01105_main_a84e5f08_obf_prov.zip

## Consequences for our layout

1. Separate source-video dimensions, output surface dimensions, visible render
   region and physical panel dimensions. The PCM5 package's 448 x 448 render
   region does not establish a higher-resolution visible panel than ours.
2. Adopt the calibration method: determine the visible aperture and offsets
   before selecting safe insets. Do not transplant PCM5's -96 offset, safe-area
   coordinates or 209 x 125 mm metadata into PCM4.
3. Our current 200 x 200 mm metadata remains uncalibrated. PCM5's configuration
   does not resolve the uncertainty over the earlier 121 x 121 mm assumption.
4. The proposed PCM4 rectangle 74,74,300,300 is still only a candidate for a
   centered circular aperture. It has not been applied or validated in vehicle.
5. Larger encoded input alone is not evidence of improved visible text. Verify
   phone layout, cropping and physical-size metadata together before changing
   our advertisement. No claim is made that any one change fixes small text.

The physical-size limitations and earlier circular geometry calculation are
documented in `PCM4_APPLE_MAPS_LAYOUT_REVIEW_20261101.md`.


## Subsequent layout candidate update

The workspace now uses provisional 121 x 121 mm metadata and safe rectangle
(74,74,300,300), retaining the 448 x 448 canvas. Earlier descriptions in this
report record the pre-change state. See PCM4_LAYOUT121_UPDATE_20261101.md for
the compiled r8-menu20-layout121 candidate, recovered October commit history
and validation limits. The existing SD card was not changed or ejected.
