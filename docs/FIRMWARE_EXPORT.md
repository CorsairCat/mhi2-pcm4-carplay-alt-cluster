# Export firmware from a PCM4 for porting

The firmware export card copies what a port needs straight from a running PCM4,
so a new train can be supported without its update package. It only reads
from the PCM and writes to SD1. It installs and changes nothing.

Card: `pcm4-firmware-export-porting-set-2026-12-16-sd.zip`.

## Before you start

- The unit needs working GEM access and the M.I.B. SD1 launcher, the same as
  for the installers. See [installation through M.I.B.](INSTALL_WITH_MIB.md).
- Use a **separate** SD card, formatted FAT32, with at least **400 MB** free.
  Don't reuse a CarPlay install card.
- Keep the engine running or the car on a charger. The export takes several
  minutes, and the PCM must not shut down part way through.

## 1. Prepare the card

1. Extract the ZIP to the **root** of the card. The root must hold `esd/`,
   `pcm4-firmware/`, `README.md` and `SHA256SUMS`, with no extra folder level.
2. Optional: on a computer, check the files against `SHA256SUMS`
   (`shasum -a 256 -c SHA256SUMS` on a Mac, `sha256sum -c SHA256SUMS` on Linux).
3. Eject the card normally.

## 2. Run the export

1. Insert the card in **SD1**.
2. Open GEM (on PCM4: hold **CAR + TUNER** on the home screen).
3. Open **PCM4 Firmware Export**. The display may show the underscores as spaces.
4. Select **Export firmware files to SD1**.
5. Wait. The screen shows the train and MU, then "Named files done. Copying
   the porting set.", then one "Copied ..." line per area.
6. Wait for the last line:
   - `Export complete: .../exports/<time>-<id>`: everything copied.
   - `Export incomplete. ...`: some files are missing or failed. Keep the card
     as it is; the files that did copy are still useful.
7. Leave GEM, then remove the card.

If the menu doesn't appear, check that `esd/Launcher-sda0.esd` is at the card
root and that the card is in SD1, then leave and re-enter GEM.

## 3. Send it back

On a computer, open `pcm4-firmware/exports/` on the card and send the **whole**
new folder (zip it), complete or not. Also mention the car model and year.
Send it privately: it contains OEM firmware.

## What is in the folder

| File | Contents |
|---|---|
| `version.txt` | Train and MU from the unit, plus the app image build labels |
| `result.txt` | `COMPLETE` or `INCOMPLETE` |
| `sources.txt` | Where each named file came from, and anything missing |
| `SHA256SUMS` | Checksum of every copied file |
| `dio_manager`, `lsd.jxe`, `libairplay.so`, ... | Named files the build tools read |
| `hmi-classes.txt` | HMI image hash and the classes the add-ons patch |
| `tree/` | Porting set: stock programs, libraries and configuration, about 200 MB |
| `inventory-*.txt` | Names and sizes of the rest of the image |
| `processes.txt`, `ports.txt` | Running program names and open ports |
| `porting-summary.txt` | File count, copy failures, `rdiserver` / EXLAP present and running |
| `tree-failures.txt` | Only if a copy failed |

## What is never exported

- `/mnt/persist` (phone pairings and unit data), except the saved firewall
  originals from an earlier CN install.
- This project's own installed files.
- Hotspot and account configuration, private keys and certificates, password
  files, and crash dumps.
- HMI artwork, fonts, navigation and speech data.
- Program arguments (the HMI command line contains the VIN), and every line
  of the version table except train and MU (the others can hold serials).

## Troubleshooting

| What you see | What to do |
|---|---|
| Menu missing | Card in SD1, `esd/` at the card root, leave and re-enter GEM |
| `Requesting writable SD1.` then stops | The card is read-only or the lock switch is on; reformat FAT32, copy again |
| `Export incomplete` | Send the folder anyway; `sources.txt` and `tree-failures.txt` show what is missing |
| Card full | Use a card with at least 400 MB free, or delete old folders under `exports/` |

For maintainers: the collector is `gem/export-firmware.sh` and the card is
built by `tools/package_firmware_export.py <release card> <output zip>`. Check
the returned HMI image with `tools/identify_pcm4_hmi_classes.py`.
