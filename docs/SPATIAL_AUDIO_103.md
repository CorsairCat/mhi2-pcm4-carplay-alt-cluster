# Spatial audio on PCM4: buffered media stream (type 103)

Status: feasibility study and first implementation for MU1476. **Not car-tested.**
The feature is behind a settings switch that is off by default; with the switch
off the receiver offers and does exactly what 0.8.5-rc5 does.

This page is written from our own analysis of the stock PCM4 binaries and of
the upstream hook (luka-dev/mib2q-carplay-rgi, commit a76f469, `hook/audio/`
and `docs/audio/`). It quotes no accessory specification.

## 1. What the feature is

iOS can send media two ways:

- **realtime** stream (wired type 100, wireless type 102): stereo AAC-LC over
  RTP, rendered by the stock receiver. This is what every release so far uses.
- **buffered** stream (type 103): the phone pushes compressed audio far ahead
  of playback over a TCP connection and steers playback with rate/anchor
  commands. Only this stream carries multichannel audio (APAC 5.1 and 5.1.2).

The stock 210.81 receiver in PCM4 knows nothing about type 103, so the hook has
to provide all of it: the offer, the stream set-up, the TCP receiver, the
playback commands, decoding and PCM output.

## 2. Seams the upstream implementation needs, and PCM4 (MU1476)

Checked against the MU1476 stock `libairplay.so`
(sha256 `bd0fff7f7345d584…`, 210.81) and `dio_manager` (`0d81a2180cc684a2…`).

| Seam | Upstream (Audi) | PCM4 MU1476 | Result |
|---|---|---|---|
| `/info` audio format entry for 103 | adds an entry in `AirPlayReceiverServerPlatformCopyProperty` | our wireless module already rewrites `/info` in `cp_advertisement_info` (`on_server_info_final`) | present, no new seam |
| `mainBuffered` feature in the control SETUP answer, paired `mainBufferedInfo` in `/info` | `on_setup_response` / `on_server_info` | same framework seams exist in our hook | present |
| Media SETUP with a type-103 descriptor | stock logs "Unsupported stream type" and goes on | same code: string at `0x94868`, reference at `0x24cc0`, branch to the loop continuation `0x24224` without an error | present; the hook appends its own answer stream |
| RTSP methods for playback control | upstream swaps a private HTTP callback (per-image address) | not needed: the wireless module's `on_request` seam sees every request on the paired control connection before the stock dispatcher | present, simpler than upstream |
| Answer bodies (binary plist) | private "set plist response" helper at a per-image address | exported `CFPropertyListCreateData` + `HTTPMessageSetBody` (already used by the wireless module) | present, no private address |
| Data port + buffer size in the SETUP answer | hook-owned listen socket | hook-owned listen socket; TCP 6030–6032 is already open in `pcm4ac-firewall.rules` | present |
| Session network clock (for anchors) | `AirTunesClock_GetSynchronizedTimeNearUpTicks`, clock pointer at session+5072 | exported at `0x2a930`; clock slot session+5072 (e.g. `0x20a08`), timing port session+5084 | present, same offsets |
| Address family of the session | byte at session+85 | same (`0x24a44`) | present |
| Stock main stream tracking (route priority) | interpose `AudioStreamPrepare` / `AudioStreamStop`; stream type at +108, audio type at +112 | exported at `0x44910` / `0x46140`; offsets +108 (`0x44954`) and +112 (`0x44980`) | present, same offsets |
| Audio route claim / release | `dio::CDIOManager::s_audioTypeCallback` / `s_audioTornDownCallback` | exported by `dio_manager` at `0x155860` / `0x1557c4` | present |
| 6-channel PCM output | QSA `snd_pcm_*` on the entertainment device | PCM4 has no QSA; see section 3 | different, see below |
| AAC-LC decode | Cinemo | Cinemo is absent; `nvmedia_aac.c` (libnvmedia_audio.so) from 0.7.x | present |
| APAC decode | optional `libcarplay_apac.so` | same library, rebuilt for the PCM (section 5) | present, optional |

No blocker was found. The one place where PCM4 differs in kind is PCM output.

### Other profiles

Three distinct stock libairplay images exist across our nine profiles:
`193a4fd9…` (MU0815/0816/0818), `816f1fa8…` (MU1022/1101/1302/1394) and
`bd0fff7f…` (MU1476 and MU1502, identical bytes). All of them export the four
symbols above, and all checked `dio_manager` images export the two route
callbacks. The session offsets were only verified in the `bd0fff7f…` image and
the audio driver side only on MU1476, so the feature is enabled per profile:
`spatial_audio=on` in `regions/mu1476.conf`, `off` everywhere else (including
MU1502, which shares the libairplay bytes but not a verified audio stack). With
`off` the type is never offered, whatever the settings switch says. The hook
also refuses when the loaded libairplay does not have the expected instruction
words at the verified addresses.

## 3. PCM output on PCM4

The stock receiver plays through `dio::CAudioDriverIF` (vtable `0xaa400` in
libairplay), a thin wrapper around `libnvaudio`. `get_audio_path` (`0x43a70`)
chooses the device: telephony → `TEL2`, speech → `ANN4`, everything else on the
main stream → `MPL5`; the alternate stream (navigation prompts, alerts) uses
`ANN3`.

Two ways to get six channels onto `MPL5` were considered:

1. **Intercept the stock `CAudioDriverIF` object** of the realtime stream and
   feed it our PCM. Rejected: the stock object is configured for stereo before
   we see it, format is fixed per handle (`nvaudio_set_pcm_info` refuses a
   second call), and this path would sit inside the realtime stream we must
   not disturb.
2. **Own handle through libnvaudio** (chosen): `nvaudio_pcm_open("MPL5")`,
   `nvaudio_set_pcm_info` {48000 Hz, 2 bytes, 6 channels},
   `nvaudio_create_metadata` with channel mask `0xFC` (stereo AAC: 2 channels,
   mask `0xC0`), `nvaudio_pcm_write`, `nvaudio_pcm_close`. The format belongs
   to the handle, so closing ours leaves the stock defaults untouched.

Rules that follow from this choice:

- The handle is opened only while the buffered stream is playing, has audio
  queued, and **no stock main stream is open** (the route rules of upstream
  `media_route.h`: a stock main stream always wins, and after its last stop we
  wait 50 ms before claiming again).
- As soon as the stock receiver prepares a main stream (phone call, Siri,
  alert, or realtime media), our handle is closed first and playback of the
  buffered stream is held; nothing is written while a stock stream owns the
  route.
- The alternate stream (`ANN3`, navigation prompts) and the cluster path are
  not touched at all.

Open points that only a car can answer: whether `MPL5` accepts 6 channels on
every amplifier coding (the device reports its maximum; on refusal we fall back
to a stereo fold-down and log it), whether `nvaudio_pcm_write` blocks (the
writer is clock-paced so it does not depend on that), and the real output
latency (used for the anchor; first value 180 ms as upstream).

## 4. Formats and channel handling

Offer (in preference order): APAC 48 kHz 5.1.2, APAC 48 kHz 5.1, AAC-LC 48 kHz
stereo. Without the decoder library only AAC-LC stereo is offered; without an
AAC decoder nothing is offered.

- APAC 5.1.2 → decoded to 8 float channels → our fold to 5.1
  (`cp103_fold_512` in `spatial103_core.h`) → linked limiter → S16, 6
  channels, mask `0xFC`. Layout `0x00c20008` is L R C LFE Ls Rs Ltm Rtm
  (Apple's public CoreAudio header): the heights are top-middle. Each height
  goes at 0.5 into the front and 0.5 into the surround of its side (equal
  split, −3 dB height power, the same total as the Dolby AC-4 default fold);
  centre and LFE pass at unity. Layout `0x00b80008` (C L R Ls Rs LFE Vhl Vhr)
  is reordered and folded the same way; any other 8-channel layout is refused.
  Upstream's helper (heights only into the surrounds, LFE halved) is no longer
  used for 5.1.2: it gave 5.1.2 tracks 6 dB less bass than 5.1 tracks.
- Linked limiter on all six-channel output: one gain for the whole 1024-frame
  block (the block is complete before it is written, so no extra latency),
  ceiling 0.98, 64-frame ramp, ~150 ms recovery. `limiter blocks= limited=
  min_gain=` is logged when the player stops.
- Channel statistics, once per stream after ~30 s of multichannel audio, in
  the decoder's own order: level, share of energy below ~120 Hz (the LFE is
  near 100 %) and the correlation of the pairs that separate fronts,
  surrounds and heights (`channel stats layout=…` lines). The 8-channel order
  has never been measured; these lines confirm it from the first car log.
- APAC 5.1 → decoder order (C L R Ls Rs LFE) reordered to L R C LFE Ls Rs → S16.
- AAC-LC stereo → `nvmedia_aac.c` → stereo, mask `0xC0`, no upmix.

We do not claim Dolby certification to the phone (the optional marker upstream
sets for the badge is left out).

## 5. CPU budget

Upstream measured the decoder on the target instruction set (QNX 6.5 armle-v7
under an instruction-counting emulator, `apac_decoder/PORT_STATUS.md`, stage k):
about 1.05 million instructions per packet for the whole chain on 5.1 content,
worst packet 1.33 million, 49 million instructions per second of audio. A
packet is 1024 frames (21.3 ms). That was 2.9 % (worst 3.7 %) of one 1.7 GHz
core at one instruction per cycle.

The PCM4 processor is slower per cycle than that reference. With a pessimistic
0.5 instructions per cycle at 1.3 GHz the worst 5.1 packet costs about 2 ms of
its 21.3 ms (roughly 10 % of one core); 5.1.2 has two more channels, so about a
third more. This is an estimate, not a measurement on the PCM.

## 6. Where the decoder comes from

The APAC decoder is **not** in this repository. Upstream's `apac_decoder/` is a
C++ port reconstructed from a third-party head unit library; the codec itself
is unpublished. The hook only contains the loader and the C function-table
interface, loads the library with `dlopen` when the switch is on, and works
without it (stereo offer). How and whether the binary is shipped is the
owner's decision; the build recipe and the binary are kept outside git.

## 7. Settings switch

"Spatial audio (5.1, BOSE/Burmester)" on the PCM4 CarPlay settings page, off by
default. It follows the video bundling switch: the page writes a request, the
keeper creates or removes `/mnt/persist/pcm4-wireless/spatial-audio.enabled`,
and the hook reads the file when a CarPlay session starts. A change applies at
the next session. On a profile with `spatial_audio=off` the keeper refuses the
request and the switch stays off.

Each session logs one line with the switch state and the offer, for example
`[dio-spatial] session start: switch=on profile=ok decoder=ok offer=66,65,23`.

## 8. Status of the implementation

Built and host-tested; not car-tested.

- Hook: `gpl-source/hook/hook/wireless/spatial103.c` (receiver, player, control
  verbs, route hand-over), `spatial103_core.h` (rules without I/O). Tests:
  `tests/spatial103_core_test.c` and `tests/spatial103_glue/` (the receiver
  against test doubles: switch off, firmware not enabled, decoder library
  missing, a full 5.1.2 session with a call, pause, flush, a stereo item and
  teardown, and a device that refuses six channels).
- Gates, all required: the settings switch file
  `/mnt/persist/pcm4-wireless/spatial-audio.enabled`; `spatial_audio=on` in the
  card's `region.conf` (MU1476 only); the libairplay instruction words of
  section 2 at run time; the dio_manager route callbacks; a working AAC
  decoder. The multichannel formats additionally need the decoder library.
- Settings page: "Spatial audio (5.1, BOSE/Burmester)", after "CarPlay before
  navigation". Disabled with "Not available on this PCM version" unless the
  keeper reports `spatialok=1`. Applies at the next CarPlay session.
- 5.1.2 to 5.1: heights split equally into front and surround of their side,
  LFE and centre at unity, then the linked limiter (see above). To check in
  the car: `layout=` of the first 5.1.2 item, the channel statistics, bass on
  the same track in 5.1.2 and 5.1, each channel from the right speaker, and
  `limited=` over a few Atmos albums (expected near zero).

Not implemented: loudness normalisation from the stream's per-item gain
values, exact start at the anchor's network time (playback starts when the
first packets are decoded), the older non-APAP packet format, and storing a
cookie sent by the separate cookie request (the cookie inside each packet is
used). Open until a car test: whether `MPL5` takes six channels with mask
0xFC and what the amplifier does with them, the real output latency (180 ms is
reported), and whether a pause that closes the device cuts audible audio.

