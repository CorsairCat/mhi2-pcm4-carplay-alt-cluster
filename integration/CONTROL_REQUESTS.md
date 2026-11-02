Current cluster content selector: see PCM4_CLUSTER_VIEW_20261101.md in the release. GEM PCM4_Cluster_View offers combined, map only and instruction card only, persisted with live showUI/keyframe after the matched binary upgrade.

# r8-menu20 control and video behavior

The adapter reuses Audi's alt111 control, resync and video modules unchanged
from d5b51417185fa0afefe726fa2df82815693723fd (GPLv3). See NOTICE.md and
native/audi_alt111/UPSTREAM.md. Porsche display/loader/CF/socket adapters remain
separate; source parity is not a claim of matching the working Audi binary.

All successful enabled SETUP responses advertise altScreen/viewAreas. Like the
reference, this replaces the root enabledFeatures list; stock stream entries
and stock-first setup are retained. Display metadata advertises generic, map
and instructioncard roles and real CFBoolean policy fields. Physical dimensions
are nominal200x200mm for the square profile, not measured; existing environment
options can supply measured values. One Porsche viewport and its safe area stay.

Seven guarded startup hooks cover security, info, setup, start, teardown,
PlatformControl and SessionControl. PlatformControl delegates to stock first,
then acknowledges suggestUI only for the matching active private111 session.
It does not turn arbitrary provider suggestions into showUI. Other stock return
values remain authoritative. modesChanged is observed without overriding it.
The Audi optional marker-gated experimental turn/keyframe policy is not enabled.

SHOW precedes KEYFRAME. The single-view profile already declares view0.
Repeated SETUP can request bounded STOP/SHOW reacquisition. Explicit111 teardown
attempts bounded stopUI handoff and ends the receiver; a110-only teardown leaves
private111 alive. Only NULL whole-session teardown clears private session/key
state. Key replacement still cancels and joins before reusing crypto.
Release waits at most500ms for STOP completion/handoff, then invalidates control.
Dispatch runs outside its mutex; cancellation never waits indefinitely for OEM.
A stuck dispatch can consume its single worker; it cannot retract an already
submitted OEM call or fix an OEM process/driver deadlock.

The Porsche adapter permits10s for KEYFRAME based on measured5--7.5s responses;
SHOW/STOP/VIEW retain1.5s. Three attempts, one-second retry gaps and opaque stale
callback tokens remain. The upstream control implementation is unchanged.

The phone listener tries MU1476 firewall-allowed TCP6000, then7001, then7100, then6200. Each candidate
is bound and listened on before its dataPort is published; a busy IPv6 candidate
is skipped as a whole, avoiding a split IPv4/IPv6 port. An unavailable IPv6
stack/dual-stack option permits IPv4 fallback. SO_REUSEADDR supports reconnect;
SO_REUSEPORT is never enabled. If all four candidates are occupied, auxiliary setup
fails without an ephemeral or6031 fallback. The accept wait remains cancellable.
This enforces the saved firmware policy, not a proof of active firewall rules.
Preflight and collection record active PF status/rules, interfaces, available
socket/process diagnostics and local port probes; no firewall rules are changed.

Phone input reads one complete128-byte Screen header/body, with Audi's8MiB
outer-body limit, and decrypts in order. Empty CONFIG/FRAME messages preserve codec and AES state. Bounded unknown opcodes are consumed without decoding. Fragmented phone reads wait until complete, EOF/error or cancellation; there is no ten-second receive deadline. The unchanged Audi video core validates
codec/NAL structure, permits2MiB input AUs, bounds16 queue entries/4MiB allocated
queue memory, drops dependent frames before IDR and prepends parameter sets for
consumer priming. Config changes, invalid AUs, allocation failure and overflow
reset the consumer with generation-ticket protection. Opaque Apple codec tails
are handled by the same upstream parser rather than the old strict tail reject.

A separate worker forwards nonblocking Annex-B AUs to the renderer, using a
private8-byte P4AU+little-endian-length header to preserve AU boundaries. This
local framing is Porsche-specific; it is not a phone protocol or the Audi wire
format. No queue pointer survives an unlock and no blocking network operation
occurs under the queue mutex. A stalled renderer cannot block phone intake.
Reconnect requests a new keyframe; initial priming is true only after the full
priming AU is delivered, not merely after sending codec bytes.

The renderer accepts up to2MiB+4096byte Annex-B AUs, validates framing and waits
for initial SPS/PPS+IDR before decode. The legacy plaintext Screen path is kept
for controlled tests. Accepted NvSS frames publish strict readiness; no queue
or control success synthesizes it. Java stock-page priority/freshness remains.

Bounded numeric RAM logs include listener family/port, inbound control results,
queue resets, consumer priming, native decode/readiness and HMI transitions.
No session keys, phone addresses or video payloads are logged. Collect enabled
evidence copies all three logs and verifies all eight installed identities.
Physical scanout, live iPhone input and target ABI require vehicle evidence.
