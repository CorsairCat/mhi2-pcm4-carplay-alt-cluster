# Why the PCM4 stages failed, compared with Audi

The failures are confirmed in the returned card logs. They are different
unsupported assumptions in our launcher/test/readiness code, exposed in order
as each preceding failure was corrected. Cross-compilation and host mocks did
not exercise the PCM's QNX command set and shared-memory filesystem. Earlier
claims that all commands/behavior had been validated overstated that coverage.

| Returned result | Exact boundary | Cause and correction |
| --- | --- | --- |
| SD writes, errno30 | Entry log creation | SD mounted read-only; explicit SD-only remount and real write verification now pass. |
| Exit126 | Stage0 log name / cleanup | Normal runtime lacks date/rmdir. Recovery utilities were mistakenly included in the availability check. Compiled helper now works on-car. Missing tr/cmp/printf dependencies were removed too. |
| Exit134 | Projection mock mkdir under /tmp | Test assumed subdirectories. Firmware maps /tmp to /dev/shmem; flat-file test replaces this setup. |
| errno18, exit2 | RAM marker rename/replacement | QNX rejects the rename. This is also a production renderer dependency, not merely a mock setup issue. Menu9 removes it from both executables. |

The latest returned menu8 log confirms COMMAND CHECK PASS, display mock PASS,
and explicit `FAIL: RAM marker rename/replacement: errno=18 (Improper link)`.
No physical display or integration install was requested by these mocks.

The public Audi source was reviewed on 2026-10-31. It is a source reference,
not a matched copy of the binary installed on the owner's known-working Audi.

| Boundary | Audi source | Our PCM4 implementation |
| --- | --- | --- |
| Heartbeat publication | `heartbeat()` opens its flat /tmp marker with fopen("w"), writes PID and closes. No rename. | Before menu9: temporary object + rename for the stricter generation/frame marker. That extra atomic-rename assumption caused errno18. Menu9: unlink + exclusive create + write + close. |
| Reader | File timestamp TTL; reads label/PID. | Timestamp TTL plus strict header/generation/frame parsing. Wire format stays unchanged. No read-side directory or rename requirement. |
| Singleton | Exclusive loopback UDP bind; source explicitly avoids unsupported RAM record locks. | Production renderer already uses an exclusive loopback TCP bind. Supervisor uses a flat noclobber-acquired file, not a /tmp directory. |
| Rendering | Output1, 1440x540, layer60. | Porsche-specific output0, 448x448, layer60 and different open-parameter interpretation. These differences remain separate from the current filesystem errors. |
| HMI integration | Audi bridge and stock classes; context900. | Porsche subclass/KDK handling and addon declaration. Context900 stays gated on evidence. |

Source references:

- [Audi cluster runtime](https://github.com/aberbic/Audi-MHI2-Virtual-Cockpit-Altscreen-CarPlay-AndroidAuto/blob/main/carplay/src/native/cluster_runtime.c)
- [Audi ClusterGate](https://github.com/aberbic/Audi-MHI2-Virtual-Cockpit-Altscreen-CarPlay-AndroidAuto/blob/main/hmi/src/local/mu1438/ClusterGate.java)
- [QNX 6.5 RAM filesystem](https://qnx.com/developers/docs/6.5.0SP1.update/com.qnx.doc.neutrino_sys_arch/fsys.html)

Menu9 follows the flat-object primitives used by Audi while retaining our
strict marker protocol. It exclusively creates a new object after unlinking
so an already-open reader cannot mix bytes from two publications. Readers may
see absence or an incomplete prefix during publication and reject readiness.
That brief interval can cause a transient release/reacquire; this is not atomic
publication. Permission failures that prevent unlinking are reported; removal
cannot be guaranteed when the filesystem denies it. A crashed process can leave
a marker, so the existing Java freshness/disable checks remain necessary and
must be verified on the actual target. No Java expiry behavior is claimed proven
by the current native Stage0 checks.

Readiness error logs now name the failed operation and preserve errno. Tests
cover one-byte short writes, EINTR, zero writes, ENOSPC, close/open/unlink failure,
invalid counter withdrawal, complete-prefix reads and old-reader isolation.
The projection suite also links/runs with mkdir and rename deliberately
unavailable. The target mock repeats actual RAM-object update/read/old-reader
isolation/withdrawal on the car; it does not skip readiness testing.

Both users of pcm4_ready.c are rebuilt: projection-mock-test (Stage0) and
pcm4-projection-runtime (Stages4/5). Hook/control/JAR binaries do not link this
publisher and are unchanged. Host hook/control/runtime and sanitizer suites
pass. This narrows the compatibility gap; it does not prove the remaining
on-car native mocks, HMI loading, renderer scanout or recovery. Stage2/install
and Stage5 review markers remain absent.
