# Porsche PCM4 EU K5126_1 / MU1394 wired Alt Screen port

The v0.4.0 EU SD card targets `MHI2_ER_POG11_K5126_1` / MU1394.
The source archive is
`private/MHI2_ER_POG11_K5126_1_AIO_MU1394_20230320.7z`.
The MMX `50` and `70` application images match on the DIO and HMI
launchers, AirPlay, NvSS and NvMedia. Their stage-2 images expand to identical
bytes, including the stock HMI JXE. The two stage-1 images also match on
libc and libsocket. The installer checks the actual files on the PCM.

## Native

The EU stock DIO has a different identity from the US and CN releases.
The patched EU launcher retains the stock size, interpreter and dependencies
and adds the project hook as an ELF dependency. The hook uses EU offsets for
the seven AirPlay entries and four crypto entries. All seven displaced
instruction pairs matched the reviewed guards. The EU NvSS library has a
distinct SHA-256. All 49 reviewed display instructions and the PLT import
map matched US MU1476. The candidate keeps display output 0, layer 60 and
context 900.

The EU DB-aware hook, renderer and verifier were cross-built on `home`
with `pcm4-qnx65-armv7:8.5-baa45224f18a`. The three final payload
binaries passed import checks against the EU QNX libraries.
`private/eu-k5126-port/` contains the source snapshot, firmware identities,
hook/display report and per-binary import reports. The extracted reference
files are under `private/analysis/eu-k5126/`.

## Settings and recovery

The four patched OEM Java classes converted from the EU JXE had the same
class hashes as US MU1476. The bridge, storage layer and CAR page add-ons
were rebuilt against the full EU class JAR on `home`. The resulting Java
1.4 add-ons passed exact-class, linkage, storage and widget tests. They include
the CAR page row placement and re-entry fixes. The page follows the OEM HMI
locale. The v0.4.1 EU wired card adds German, French, Italian and Spanish
for the entry, settings controls and status messages. It keeps Simplified
Chinese and Traditional Chinese, with English for other locales. The GEM
installer and recovery menu use English.

Each v0.4.0 archive offers a verified recovery export, wired install from
stock, a wired option with GEM-only controls, and stock restore. The
installer also exports the stock launchers and recovery tools during install.
Use the ZIP for the PCM's region, extract its contents to the SD1 root and
follow `README-INSTALL.md`.

The three ZIPs and their checksums are under `private/releases/v0.4.0/`.
The CN and US wired payload bytes match their Full R2 wired variants. The EU
card was assembled from the EU native and Java outputs. The release includes
wired payloads and recovery tools only. The private port workspace keeps
`package-v0.4.0.py`, the Java build log and the release fixture.
The EU localization update is under `private/releases/v0.4.1/` and uses
the same native payloads. It recognizes the v0.4.0 EU add-on for upgrades.

The CN, EU, and US v0.4.2 cards are under `private/releases/v0.4.2/`.
They release the GEM installer lock using QNX `rm`. If an older card left
the lock after installation, fully restart PCM before using v0.4.2. The EU
card carries forward the v0.4.1 translations and upgrade identities.

The release checks use saved firmware files and isolated host fixtures.
The physical EU PCM still needs a parked check of startup, USB CarPlay,
cluster output and the CAR settings page.
