# PCM4 3D car view — feasibility study

Research only (2026-12-19). Nothing was installed on a car, no repository source was changed, no
package was built. Evidence comes from the US MU1476, CN K0816 and EU K5126 firmware extracts
(read with `strings`/file listings only), a saved runtime collection from the US unit, and the
QEMU graphics work on the build host (`pcm4-emu/e-gl`). This file contains no vehicle identifiers
and no OEM artwork.

## Verdict

**Feasible.** A real-time 3D car on the 800×480 main screen is well within the Tegra 3 GPU's budget if
the scene stays modest: one model of 20k–80k triangles, lighting per vertex or baked in, one or two
DXT-compressed textures up to 1024², no shadow pass and no MSAA.

- **Expected frame rate:** 45–60 fps up to about 50k triangles. 30–60 fps at 80k.
- **Practical target:** cap at 30 fps, and draw only while the model moves. This leaves the
  compositor, HMI, navigation and CarPlay decode their headroom.
- **Uncertainty:** these are estimates from public Tegra 3 benchmarks and from the stock driver's
  capabilities. The unit's GPU and EMC clocks are unknown, and nothing has been measured on the car.
  The offscreen probe in §6 would settle this.

**Recommended path:**
1. Ship a pre-rendered turntable (sprites in an HMI page) as the zero-GPU-risk version.
2. Do the on-car offscreen GLES2 probe.
3. Only then build a native GLES2 client window that the display manager composites (option A).

## 1. Graphics stack on the unit

| Component | Evidence | Meaning |
|---|---|---|
| `libGLESv2.so` (856 KB), `libEGL.so`, `libKD.so` in stage2 `/lib` | CN K0816 rootfs on the build host; `strings libGLESv2.so` → `OpenGL ES 2.0 NVIDIA 17.45.05`, `NVIDIA Tegra 3`, `OpenGL ES GLSL 1.00` | Stock NVIDIA GLES 2.0 driver for Tegra 3. No GLES 3. |
| `libcgdrv.so` (3.3 MB, `/root/lib-target`, mapped into J9) | US/CN/EU app partitions; J9 mapping list in the saved runtime collection | Runtime GLSL compiler. `glShaderSource` works. (`libeal.so` contains `cgc version 3.4`.) |
| `libnvrm_graphics`, `libnvddk_2d(_v2)`, `libnvwsi`, `libnvcwm`, `libnvdc`, `libnvwinsys(_kd)` | stage1 / app partitions; J9 and dio_manager mappings | NVIDIA RM / 2D / window-system support beneath EGL. |
| `libGLESv1_CM/CL`, `libOpenVGU`, `libWFD.so.1` | `armle/usr/lib` | GLES 1.1 / OpenVG / OpenWF Display also present. Not needed here. |
| `libnvss_video.so`, `libnvmedia.so`, `libnvtvmr.so` | Already used by our CarPlay renderer | The video path uses KD streams, not GL. |

The driver's extension table includes `GL_NV_depth_nonlinear`, `GL_OES_depth24`,
`GL_NV_coverage_sample`, `GL_EXT_texture_compression_dxt1/s3tc`, `GL_OES_compressed_ETC1_RGB8_texture`,
`GL_OES_vertex_half_float`, `GL_OES_vertex_array_object`, `GL_OES_mapbuffer`, `GL_NV_timer_query`,
`GL_OES_EGL_image(_external)` and `GL_NV_platform_binary`. These strings are the driver's union
across chips. Only the probe's `glGetString(GL_EXTENSIONS)` shows what Tegra 3 actually exposes.
The depth24 and timer_query entries in particular need that check.

### Who already renders with GLES2

The firmware import scan (`pcm4-emu/e-gl/analysis/coverage.md`) found these GLES2 users:

| Binary | Imports | What it does |
|---|---|---|
| `displaymanager` | EGL 10 / GLES2 68 / KD 47 | Compositor and GUI manager |
| `libhybrid.so` | EGL 14 / GLES2 56 | J9's `fi.hybrid.hwg` / `a2dg` 2D renderer, using precompiled `glShaderBinary` shaders |
| `navi_func_core.so` | GLES2 33 | Navigation map renderer |
| `ssg.so` | GLES2 86 | Scene graph |
| `coverflow` | EGL 14 / GLES2 47 | A stock **3D album coverflow** app |
| `browser`, `media`, `showimage`, `loadandshowimage`, `dmminimal` | various | Other GLES2 clients |
| `libeal.so` | EGL 19 / GLES2 86 / KD 7 | A Kanzi-based engine; see below |

`libeal.so` (Kanzi `kzs*` symbols) contains `eal::api::INode3DScene`, `INode3DCamera::setPerspective`
and `IProject::getMeshData`. `libealswig.so` exposes about 1200 JNI entry points
(`de.esolutions.graphics.ealswigJNI`). However, J9 does not load it (absent from the J9 mapping
list), and the HMI JXE/ROM contains no `de/esolutions/graphics` classes. It appears to be dormant
platform code.

The stock navigation process draws the 800×480 `DISPLAYABLE_MAPVIEWER` (perspective map; an
engineering script switches 3D map data) and a 362×373 `DISPLAYABLE_MAP_3D_INTERSECTION_VIEW`.
Google Earth assets (`gemib.factory`, GLSL ES shaders, `cursor.dae`, VBO and DXT enabled in
`drivers.ini`) exist in the EU image. The stock car picture in the CAR menu is a 2D bitmap widget
(`carImage`). No stock 3D vehicle model was found.

### Composition (how a native app gets onto the screen)

From the saved runtime `dmdt gd` output and the e-gl disassembly notes:

- `displaymanager 2_lvds` is an OpenKODE GUI manager (`kdCreateGuiManagerNV`,
  `kdManageWindowsNV`, `kdAcceptClientWindowNV`). It renders one root window per display
  (800×480 `kddefaultdesktopnv` and 448×448 `kddesktop1nv`).
- Clients create KD windows:
  - `kdCreateWindow`
  - caption property `0x45` = the decimal **displayable ID**
  - size `0x42`
  - `kdRealizeWindow`
  - `eglCreateWindowSurface`

  DM receives each client buffer as an `EGLImage` (`KD_EVENT_GUI_WINDOWBUFFERS_NV`), turns it into
  a texture and composites the displayables listed in the active **context**.
- The live displayables are:

  | ID | Name | Size |
  |---|---|---|
  | 16 | HMI (J9) | 800×480 |
  | 19 | MAPVIEWER | 800×480 |
  | 18 | BROWSER | 800×480 |
  | 22 | 3D intersection view | 362×373 |
  | 23 | junction view | 362×373 |
  | 33 | Kombi map | 448×448 |
  | 60 | our CarPlay stream | – |

- Contexts are declared from Java (`DisplayManagerMIB2PorscheHigh.defineContexts`, 76 contexts;
  for example context 10 = [16,19]). They are switched through `DSIDisplayManagement.switchContext`.
  We already add context 900 for the cluster (see `JAVA_COMPOSITION_MU1476.md` and
  `PCM4_MU1476_DISPLAY_PORT.md`).
- `libdisplayinit.so` wraps this as `display_init` / `display_create_window(dpy,cfg,w,h,id)`. Stock
  `coverflow` uses it, reading its layer from the config key `process.displaylayer`. This is the
  closest stock template for a 3D client.
- `libhybrid` exports `ContextImpl_createBitmapFromDisplayLayer` (the HMI can sample a display layer
  as a bitmap inside its own scene). It also exports `createBitmapFromFile`, `createBitmapFromStream`,
  `Bitmap_updateContent` and `setTextureBuffer`. These are relevant to options B and C.

## 2. Tegra 3 capability

| Item | Value | Source |
|---|---|---|
| GPU | ULP GeForce: 8 pixel + 4 vertex shader units (non-unified VLIW Vec4), GLES 2.0 | [Notebookcheck GPU page](https://www.notebookcheck.net/NVIDIA-GeForce-ULP-Tegra-3.87135.0.html); [AnandTech Tegra 3 architecture](https://at-web1.www.anandtech.com/show/5072/nvidias-tegra-3-launched-architecture-revealed/2) |
| GPU clock | 416 MHz (T30L) – 520 MHz (T30). Peak ≈ 12 MAD × 2 × 520 MHz ≈ 12.5 GFLOPS (derived) | [Wikipedia: Tegra](https://en.wikipedia.org/wiki/Tegra) |
| CPU | 4(+1) Cortex-A9, 1.2–1.5 GHz | same |
| Memory | 32-bit LPDDR2-1066 / DDR3(L)-1333/1500: 4.3–6.0 GB/s shared by CPU, GPU, display and video | same |
| Unit RAM | 2 GB total, about 1.09 GB free in our runtime collection (`FreeMem:1092Mb/2047Mb`) | saved runtime log |
| GLBenchmark 2.1 Egypt offscreen 720p | ≈ 58–64 fps (Transformer Prime, Nexus 7) | [Tom's Hardware TF201](https://www.tomshardware.com/reviews/transformer-prime-tf201-tablet-review,3175-3.html), [Tom's Hardware Nexus 7](https://www.tomshardware.com/reviews/nexus-7-test-jelly-bean,3249-3.html) |
| GLBenchmark 2.5 Egypt HD offscreen 1080p | ≈ 9.1 fps (Nexus 7) | [GSMArena Nexus 7 review](https://www.gsmarena.com/asus_google_nexus_7-review-797p4.php) |
| GFXBench T-Rex HD offscreen | 2.1–3.6 fps; NenaMark2 37–61 fps; Real Racing 3 38 fps (low) / 15 fps (high) at 1280×726 | Notebookcheck |
| Automotive use | Audi MIB High (VCM/MMX, Tegra 3; Google Earth 3D nav); Tesla Model S used two Tegra 3 VCMs | [NVIDIA newsroom](https://nvidianews.nvidia.com/news/nvidia-tegra-3-processor-to-power-audi-s-next-gen-infotainment-and-digital-instrument-clusters), [NVIDIA/Audi 2014](https://nvidianews.nvidia.com/news/audi-and-nvidia-expand-visual-computing-in-the-car), [Wikipedia](https://en.wikipedia.org/wiki/Tegra) |

Known architectural limits (from period reviews; the probe should confirm them on this driver):

- Fragment precision is FP20, not FP32. `highp` in fragment shaders is unreliable, so keep math
  per-vertex.
- The native depth buffer is 16-bit, made usable with nonlinear Z (`GL_NV_depth_nonlinear`).
- There are no MRT and no float render targets of practical use.
- Antialiasing is CSAA (`GL_NV_coverage_sample`) rather than cheap MSAA.
- The unit's GPU/EMC clocks, the SKU and thermal throttling are **unknown**. `devg-nvclock`,
  `devg-nvsku` and `devg-nvtmon` exist, but their strings reveal no frequencies. An automotive
  part is likely clocked at or below the tablet T30.

Public triangle-throughput figures could not be retrieved (the AnandTech chart pages did not
load). Order-of-magnitude reasoning:

- **Vertex load.** 4 vertex units at about 400–520 MHz, with a simple lit vertex shader of about
  15–25 instructions, give a practical ≥20 M vertices/s. 80k triangles with indexed sharing is
  about 45k vertices; at 60 fps that is 2.7 M vertices/s, around 10–15 % of the vertex budget.
- **Pixel load.** At 800×480 with overdraw about 2, one frame is about 0.8 M fragments. At 60 fps
  that is about 46 M fragments/s, against roughly 1–2 G simple ops/s of pixel ALU. That is 5–15 %
  with 1–2 texture fetches and per-vertex lighting.
- **Bandwidth.** Colour (RGBA8) plus 16-bit depth plus DXT texture fetches come to about 0.2–0.4 GB/s.
  DM compositing of 2–3 full-screen layers at 60 Hz adds about 0.3 GB/s. Both are small next to
  4–6 GB/s.
- **Contention.**
  - DM itself is a GLES2 client of the same GPU.
  - The navigation map renders on the same GPU when visible. The 3D page would normally replace the
    map context, so the map should be idle, but this is unverified.
  - CarPlay H.264 is decoded by NvAVP/video hardware, not the 3D core. It still competes for
    memory bandwidth and for DM's composition pass.
  - J9 animations share the GPU.

  A 30 fps cap with on-demand rendering keeps worst-case GPU occupancy for the car under about 20 %.

## 3. Scene budget

| Setting | Recommendation |
|---|---|
| Geometry | 20k–50k triangles (80k is acceptable). Indexed, interleaved VBO, half-float normals and UVs (`OES_vertex_half_float`), one draw call per material, 1–6 materials |
| Lighting | Baked AO/lightmap in the texture, plus one directional light and a cheap per-vertex specular. Environment reflection via a small (64–128²) cube map, sampled per-vertex or with mediump |
| Textures | 1–2 textures, ≤1024², DXT1/DXT5 with mipmaps (0.5–1.3 MB each) |
| Depth | 16-bit nonlinear; a tight near/far around the single object makes this enough |
| AA | None, or CSAA via an EGL coverage-sample config. A 2× supersampled 400×240 → 800×480 path is not recommended |
| Frame rate | 30 fps cap; render only on input or animation, then stop |
| **Avoid** | Shadow maps (extra depth pass plus FP20 compare), PBR/IBL in the fragment shader, MSAA 4×, 2048² or uncompressed textures, transparent glass with sorting and overdraw, post-processing/bloom FBO passes, many lights, highp fragment math, runtime GLSL compile on every start (cache the program objects) |

**Expected results:**
- About 50k triangles at this budget: 45–60 fps unconstrained, 30 fps capped with large headroom.
- An "automotive configurator" look (PBR, shadows, 4× MSAA, 4K textures): about 5–15 fps, which
  is not viable.

**Comparison with stock:** stock MHI2 / MIB High already runs 3D perspective maps, 3D intersection
views, Google Earth (EU, Audi heritage) and a 3D coverflow on this GPU. A simple car is lighter
than a 3D city map. The PCM's own vehicle graphic is a static bitmap.

## 4. Integration options

| Option | How | GPU risk | Effort | Notes |
|---|---|---|---|---|
| **B. Sprite turntable** | Render 36–72 frames offline (Blender on the build host) from a user-supplied or CC0 model. Show them in an HMI page through `Image` widgets, with rotary or swipe stepping the frame | None beyond stock | 2–4 days | See the memory and loading notes below the table |
| **A. Native GLES2 client** | A small QNX process (like stock `coverflow`). Creates a KD window with a new displayable ID (via `libdisplayinit` `display_create_window`, or raw KD with caption `0x45`) and renders with EGL/GLES2. A new main-display context, e.g. `[X,16]` with the HMI drawn over it with a transparent hole, or `[16,X]`, is declared through our existing `defineContexts` / `switchContext` hook route (as for context 900) and selected when our page opens | Low–medium | Probe 1–2 days; feature 2–4 weeks across US/CN/ER profiles | See the lifecycle, input, memory and startup notes below the table |
| **C. Java-side 3D** | Not available: no JOGL/GLES Java classes in the HMI (only the native `libgluegen-rt.so`), and Hybrid `hwg` is a 2D API | High | – | Not recommended; see note below |

**Option B notes:**
- Memory: 72 × 400×300 RGBA ≈ 34 MB of HMI texture pool, which is too much to keep resident. Use
  36 frames, or decode on demand. `createBitmapFromFile` exists natively; whether our add-on jars can
  reach it, and its decode latency, must be checked.
- Quality is fixed (no free orbit), but the CPU/GPU cost is negligible and the approach is reversible.

**Option A notes:**
- **Lifecycle:** the renderer must free its window when the page closes, or it must sleep without
  swapping.
- **Input:** Java receives touch and rotary and sends yaw/pitch/zoom to the native side over the
  existing bridge pattern (`ProjectionBridge`).
- **Memory:** about 10–15 MB in total (libs already shared; mesh ≈ 2 MB, textures ≈ 3 MB,
  2–3 × 1.5 MB window buffers, 0.8 MB depth).
- **Startup:** EGL/KD init plus GLSL compile through `libcgdrv` takes an estimated 0.3–1 s. Keep the
  process resident but idle, or start it when the page opens.
- **Alternative to context switching:** sample our layer from J9 with `createBitmapFromDisplayLayer`.
  This needs tracing.

**Option C note:** `libealswig.so` (Kanzi `eal` JNI, with 3D scene/camera/mesh) exists but is not
loaded by J9 and its Java classes are absent. Loading it would put a second EGL context into the
HMI process, which risks the whole HMI.

**Legal:** use no Porsche or OEM 3D assets and no artwork extracted from firmware. Use a generic
CC0/CC-BY model or one the user supplies at install time. Keep the model out of the repository, and
convert it on the host to a compact mesh+DXT blob.

## 5. Offline testing

The QEMU lab replaces `libEGL`/`libGLESv2`/`libKD` with a passthrough to host GL
(`pcm4-emu/e-gl`, virt-gpu ring). It has already composited the J9 HMI and cluster windows through
the real `displaymanager`. That makes it suitable for:

- **functional** checks: KD client window, displayable caption, context switching, page lifecycle,
  input bridge;
- shader syntax checks, with the caveat below.

It cannot measure performance. The host GPU compiles the GLSL, so Cg/FP20 quirks are not
reproduced. Some calls are dropped, including `glPolygonOffset` and `glUniform{2,3,4}i`.

## 6. Minimal on-car probe (design only — not built, not run)

`gl3dprobe`, launched from GEM or our runtime, phase 1: **offscreen only**, so nothing appears on
screen and DM composition is untouched.

1. Run at priority below the HMI (for example 8). Use a 20 s total budget and abort if any frame
   exceeds 200 ms.
2. Set up EGL: `eglGetDisplay(EGL_DEFAULT_DISPLAY)`, then an ES2 context with a 1×1 pbuffer (or
   `OES_surfaceless_context`), and an FBO of 800×480 RGBA8 + DEPTH16 (also try depth24 if exposed).
3. Log the following to SD as CSV/text:
   - `GL_VERSION`, `GL_RENDERER`, `GL_EXTENSIONS`;
   - the EGL config list (samples / coverage);
   - `GL_MAX_TEXTURE_SIZE`, the vertex-uniform and varying limits;
   - `glGetShaderPrecisionFormat`;
   - `/dev/nvsku` SKU fields.
4. Benchmark a procedural mesh (subdivided torus/box at 10k, 25k, 50k, 100k and 200k triangles):
   - vertex-lit shader with 1 DXT1 texture, versus a per-pixel-lit shader with 2 textures;
   - `glFinish`-bracketed frame times over 60 frames per case;
   - plus a GLSL compile time.
5. Run it three times: HMI idle, nav map visible, CarPlay streaming. Log `pidin` CPU for DM, J9 and
   nav before and after each run.
6. Phase 2 (after review): repeat with a visible KD window on an unused displayable ID inside a test
   context, then measure end-to-end composited fps.

## 7. Open items

- The unit's GPU/EMC clocks and thermal throttling behaviour.
- The real extension list (depth24? timer query?).
- Whether DM composites a non-declared displayable ID, and what the cost of an extra full-screen
  layer is.
- Whether add-on jars can use `createBitmapFromFile` / `createBitmapFromDisplayLayer`.
- Free HMI texture memory (`ContextImpl_allocatedVidMem`).
