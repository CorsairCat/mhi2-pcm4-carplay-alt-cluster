# Wireless Full R2 QNX shell audit

The audit covers the CN MU0815 runtime and saved firewall cards and the US
MU1476 runtime card. It uses the October PCM command execution trace,
normal firmware inventories, the December CN feedback bundle, and the
scripts inside the released ZIPs.

| Item | Evidence and correction |
| --- | --- |
| `rmdir` | CN logged a failure after the first wired install and a stale lock on the next attempt. The December 14 packages remove exclusive scratch directories and the installer lock with the available `rm`. |
| `date` | The October audit and normal CN and US inventories found no external command. The wireless GEM launcher previously called it before opening a log. The card now uses its proven `pcm4tools.exe stamp` helper and can log under a PID-based name if the helper fails. |
| `cmp` | The normal inventories lack this command. Binary comparisons in staging, dispatcher verification, reset, promotion and saved-profile validation now use SHA-256 through the card's existing `pcm4-verify`. The card installs a verified copy for boot and runtime comparisons. |
| `printf` and `tr` | The audit found no external programs. Wireless scripts use shell `echo` for fixed records and process PF output as files. |
| `unset` | An earlier CN GEM trace stopped at `unset LD_PRELOAD` under `set -eu` before the installer ran. The shell can return a failure for absent variables. Wireless SD packagers check the outgoing scripts, including GEM wrappers, and reject bare `unset` calls before writing the ZIP. |
| Shell and command paths | The on-car trace executed `sh`, `on -f mmx`, `cp -p`, `mv`, `chmod`, `awk`, `tail -n`, `kill -0` and `wait`. The wireless boot scripts set the normal application utility paths. |
| PF | Both normal firmware inventories include the MMX `pfctl`. GEM promotion bounds each PF read to five seconds and requires readable, matching rules and a verified session. The temporary runtime card still makes direct live PF calls at boot and during cleanup. The saved card checks its profiles by hash before updating them. |
| Native networking tools | The firmware inventories contain the `pfctl`, `uaputl`, `route`, `ping` and application `mdnsd` binaries. The normal CN boot image provides `ifconfig`. |

The shell audit leaves the native CarPlay binaries and firewall rule contents
as they were. The rebuilt ARM verifier passed the import gate against CN and
US libc. An isolated QNX guest confirmed the matching-file comparison,
but the guest did not complete the full shell sequence. The target
command evidence comes from the earlier on-car trace. The shell changes revise the staged payload manifest. Reset an
already staged trial with its corresponding card strategy and fully restart
PCM before staging the refreshed ZIP.

Host fixtures exercised staging, firewall readback and timeout, promotion,
runtime-to-saved switching, partial saved-profile recovery, and exact wired
and saved-profile restoration. Live PF readback, SD and system mount behavior,
and phone pairing still require the PCM.

The wireless packagers check the staged payload manifest before writing a ZIP.
For Full R2 cards with the GEM entry script, they also exercise the packaged
Test, Reset, Install and Install status wrappers. The host fixture simulates
QNX returning an error from `unset` and SD1 refusing the first log write. It
checks that Test and Reset log the MMX result and that Install publishes its
result after the GEM console returns. Check an existing release with
`python3 wireless-us/gem_gate.py path/to/card.zip`.
