# Bounded local-video reconnect: r8-menu20-reconnect-grace

This release retains the latest shell supervisor and adds a three-second
transport reconnect window to the renderer. It does not establish the cause of
the original 10–15 minute disappearance.

## Behavior

After a successfully decoded framed picture, local EOF or a socket read error
retains the existing decoder surface and readiness heartbeat for up to three
seconds. A reconnect reuses the display, discards partial wire bytes, and requires
SPS/PPS plus an IDR before decoding resumes. The logical projection generation
and cumulative decoded count are retained across this short transport recovery.
Only a successfully decoded picture clears the original deadline; repeated empty,
partial, or delta-only connections cannot extend it. On expiry, readiness is
withdrawn, the display is closed and the listener accepts a fresh session.

Malformed input, decoder errors, explicit stop, and owner/supervisor loss retain
immediate cleanup. Legacy raw Screen connections retain their prior cleanup
policy. A genuine phone disconnect may consequently leave its last picture for
up to three seconds; this is not an unbounded stale-picture policy.

A quiet connection does not decode frames again. The renderer waits in select
with a 200 ms timeout, refreshes ownership roughly every 500–600 ms while idle,
and updates the supervisor progress snapshot about once a second. Those updates
do not intentionally buffer video or delay each frame. Java checks readiness
about every 200 ms, so initial takeover includes that polling delay plus OEM
switch/presentation time. These are configured timings, not measured vehicle
latency. During a blocked vendor call neither heartbeat nor progress advances.

## Audi comparison and packet limits

The pinned Audi renderer writes its PID to /tmp/mu1438-cluster-active and refreshes
that RAM marker at roughly 500 ms intervals while reading/waiting. It retains a
surface across a bounded three-second local transport recovery. Our marker uses
two alternating complete records rather than Audi's single PID file.

Both implementations assemble complete frames across TCP reads. TCP loss does
not normally remove bytes from the delivered stream: later bytes wait behind
retransmission, or the connection fails. If the sender itself omits bytes or
announces an incorrect length, subsequent frame bytes can instead be consumed as
the unfinished body. That can produce invalid video or decoder failure; structural
validation does not fully validate H.264 syntax. A generic main-loop watchdog
cannot detect incomplete assembly while the loop remains responsive.

Audi has a five-second deadline for a partial read. Our normal connected framed
path still has no equivalent assembly deadline; this release specifically changes
EOF/read-error surface retention. Its three-second deadline also applies while a
reconnecting client sends incomplete data. A future assembly deadline should
apply only after a header/body starts, not to a legitimately quiet/static map.

No supervisor policy, phone-facing ports, firewall, Java addon or layout is
changed. No native supervisor or renderer watchdog thread is reintroduced.

## Delivery

See the accompanying build record and test logs for validation. Host execution
uses synthetic NvSS, not actual Tegra/QNX hardware. On-PCM validation remains
pending. Use the matched Stage5 restore/reinstall sequence from
PCM4_SHELL_SUPERVISION_20261101.md; replacing the SD payload alone does not change
files already installed on the PCM. Leave PATCH mounted.
