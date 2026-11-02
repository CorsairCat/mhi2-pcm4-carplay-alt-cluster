# Five-second incomplete-packet deadline: r8-menu20-frame-deadline

This release retains shell supervision and the three-second transport reconnect
window. It adds a five-second assembly deadline to the renderer's local video
receiver. The cause of the original delayed override loss remains unconfirmed.

## Exact behavior

The deadline starts when the first byte of a new packet is consumed. Header and
body must finish within five seconds total. More partial bytes do not extend it.
It also covers a complete frame header followed by no body bytes. With the
normal 200 ms select interval, timeout handling can run shortly after five
seconds; this is not a hard real-time guarantee.

The deadline resets only after a complete packet is assembled, before decoding.
Coalesced packets each get a separate deadline. The legacy raw-Screen parser is
fed at packet boundaries so it follows the same rule. No deadline is active
between complete packets: a static/quiet picture can remain indefinitely.

On expiry, runtime-partial-frame-timeout records the event and only the local
hook/renderer socket is closed. Partial bytes are discarded. If a framed picture
was already displayed, the existing surface/heartbeat is retained for a bounded
three-second reconnect, requiring codec parameters and a fresh IDR to resume.
Repeated/partial reconnects cannot extend that original recovery deadline. The
legacy path retains immediate display cleanup. Explicit stop, malformed input,
decoder errors and owner/supervisor loss retain their existing cleanup policy.

The renderer process keeps running on an assembly timeout. The hook reconnects
and requests a keyframe through the existing output path. While its queue is
empty, the hook checks for peer EOF using nonblocking MSG_PEEK at most once per
200 ms; it no longer requires another phone frame/send to notice the closed
socket. An unexpected reverse-direction byte or socket failure also ends that
local connection. Therefore these socket recoveries do not consume the shell's
renderer launch budget.

## Audi comparison

The pinned Audi read_exact_frame checks a five-second elapsed bound once that
individual header/body read has consumed some bytes. Our deadline bounds the
whole packet from its first header byte, including a header followed by no body.
This is deliberately explicit rather than claiming byte-for-byte timing parity.
Both permit ordinary quiet gaps between frames after successful decoding.

A sender that supplies wrong lengths or omits bytes can still mix subsequent
frame bytes into the current body before the deadline. Framing/structural checks
are not a complete H.264 validator. Decoder errors close the session; a blocked
vendor call relies on the external supervisor's progress check. This deadline
does not interrupt a decoder call that has already started.

## Restart allowance

Unchanged: three renderer launches total per shell run, including the first;
two-second backoff. There is no supervisor replacement loop. Increasing that
budget would not fix a repeatable driver fault or prove driver resources recover
after process death. Packet assembly failures now recover at the connection
level. Revisit process restart counts only with failure-time evidence of repeated,
otherwise successful decoder recovery; no new retry policy is introduced here.

## Validation and installation

Production-timing host tests cover a partial header, complete header with absent
body, trickled body, successful completion before expiry, coalesced packet timer
boundaries, a quiet connection beyond five seconds, clean keyframe recovery, and
legacy packet expiry. They use the actual renderer with synthetic NvSS. Existing
runtime, reconnect, shell-supervisor, menu and installer checks are also recorded
in private/releases/r8-menu20-frame-deadline-build/.

The actual hook regression closes its output consumer gracefully with no new
phone AU queued, requires a new connection and keyframe request, then supplies an
IDR and verifies delivery. This covers the counterpart needed for idle timeout
recovery; it does not claim the phone always honors a keyframe request.

All native stages are cross-compiled with the existing QNX Docker toolchain on
SSH home; saved-PCM libc/libsocket import gates are recorded. The Java addon,
supervisor policy, layout, phone-facing ports and firewall are unchanged.
No on-PCM execution or long-session result is claimed. Use the matched Stage5
restore/reinstall sequence in PCM4_SHELL_SUPERVISION_20261101.md. Updating PATCH
alone does not update the installed PCM. Leave the card mounted.
