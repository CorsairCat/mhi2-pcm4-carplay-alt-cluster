# CN MU0815 wireless CarPlay discovery audit

## A7 receiver crashes during START

A7 contains the CN crash-evidence build. The saved firewall boot reached
autoconfiguration, mDNS, Bluetooth iAP2 and SI activation. The CN fallback
identity validated after the missing stock display-name message.

SI session 1 admitted PID 16687223. It crashed at 00:07:28.313. SI spawned
PID 16781427 for the same session, and it crashed at 00:07:31.221. Both are
SIGSEGV on thread 15, before receiver READY. Subsequent Bluetooth attempts
waited for SI cleanup and fell back after about 12 seconds.

Both matching QNX cores give PC `0x7849fe10` and LR `0x78057ccc`. Their
link maps place PC at `libutil.so+0x3fe10` and LR at
`libcarplay_hook.so+0x57ccc`. The exact returned hook has a `blx r5`
at `+0x57cc8` inside `send_location_string`. That branch calls the
`util::UnicodeString8::utf8() const` function resolved by the hook.
All six unique A7 cores share this PC and LR. The evidence identifies the
failing conversion path while leaving the conversion ABI and object
lifetime unverified.

The CN A7 trial keeps both native GPS delivery slots intercepted in the
wireless child and drops the samples before that conversion. It also delays
transport readiness until setup returns and checks SI ownership after each
successful START under the shared startup deadline. The trial keeps the
saved firewall and wired payload from the crash-evidence build. Native
teardown ordering remains open. The A7 cores place the observed crash in
GPS delivery during startup.

Both MU0815 firmware images contain the same `libutil.so`. Its
`UnicodeString8::utf8` entry at `+0x3fdfc` takes the result buffer in
`r0` and the source object in `r1`. The old hook passed a single
argument, and the A7 cores show `r1=0` at the first source field load.
The follow-up trial reads the bounded NMEA byte span while the stock GPS
job owns its source string. A signature check of the library's inline
and heap storage instructions controls whether the hook forwards the
samples. The existing wireless media hook still validates the NMEA
checksum and requires an active phone location subscription.

## December 15 stock-card return

The returned wireless payload matches the CN Full R2 uplink fallback card.
The backup and trial staging actions completed successfully. After restart,
the trial was consumed but wired was selected. `filter.wired` was empty and
the runtime log reports `CN PF prepare root failed stock safeguard validation.`
The evidence shows no runtime startup, filter application or integrator
control socket. The attached capture ends before any CarPlay discovery.
It does not establish when the stock firewall first loaded its rules.

The trial script creates `filter.wired` with shell redirection and writes
`pfctl -sr` stdout straight into it. The stock safeguard check reads that
file after the command returns. The returned log reached that check without
reporting a command failure, and the returned capture was exactly zero bytes.
The same command path preserves nonempty output in the host fixture. The
capture does not show why the on-unit command wrote zero bytes.

The next build retries empty startup readbacks within the existing three
attempts. A nonempty invalid ruleset still selects wired immediately. No
anchor write occurs before the root satisfies the existing safeguards.

The separate saved-firewall card stages all four profiles before the trial
reboot. Its startup readback is read-only. It retries once when the active
rules are empty or still show the stock rules without the CarPlay anchor.

Reviewed the CN runtime firewall reattachment field-check card, both modified
on-car returns, and the v18 package's notes. No evidence from the newly
reported boot accompanied the symptom. The audit can establish whether a
captured input is incompatible and where that input stops our current card.

## Strongest offline match for the reported symptom

The native hotspot configuration captured in
`wireless-uaputl-cfg-observed.txt` contains `Channel=1,2`. The shipped
`wireless_autoconf` looks up the `Channel` key, calls `strtol` in base 10,
and rejects a nonempty remainder or a value outside 1–13. This is visible
in the ARM instructions at `0x1038dc` through `0x103938` in the executable
from the reattachment card. The comma and second channel make the actual
captured value invalid for that parser. The parser does handle quoted
values, so quoting of the SSID alone is not the identified channel failure.

Our runtime invokes autoconfiguration before opening the live firewall
anchor or starting the daemon. If the vehicle presents the same config
format, the hotspot can broadcast while the runtime retries
autoconfiguration. The modified v18 path re-seeded the config before passing
this stage. Our card uses the native config as-is. The current boot's
`runtime-tail.txt` is needed to see whether it encountered this input.

## Other gates

| Gate | Offline result and evidence |
| --- | --- |
| Trial selection | The boot dispatcher can fall back to wired if the trial was already consumed, PF preparation fails, or the second service times out waiting for the boot decision. Compare `trial.pending`, `trial.consumed`, `decided` and `active` in `state.txt`. A stock AP can remain visible during a wired boot. |
| Bluetooth prerequisite | The shipped autoconfig also waits for the controller Bluetooth address and a valid device ID. The earlier return recorded Bluetooth address retries. Repeated prerequisite messages with no successful autoconfiguration point to this stage. |
| Daemon identity and config | The packaged runtime requires readable framework and DIO config files and a successful `--check-config` before PF open. The daemon binary contains the `iap2.accessoryIdentification` field names and missing-field diagnostics. v18's author reports needing a DIO identity overlay, and both modified runs recorded an overlay before config success. Our card uses the existing PCM identity. No unmodified config from the reported boot is available to verify its fields. |
| Firewall open or later rule loss | Replaying the full on-car root capture through the shipped validator produced the exact anchor placement and original root after stripping it again. The modified return read back all 16 expected anchor rules. Our fixture also verified safe reattachment and rejection of malformed roots. An open failure still prevents daemon startup, and a later root or anchor mismatch stops the runtime. A successful PF load only verifies rules, with no phone packets captured by these tests. |
| CarPlay offer and association | The same daemon contains the HMI wait, uplink timeout, outbound iAP2 request, and iOS-decline messages. The prior modified run ended at its uplink fallback. The return contains no later result showing that iOS received or accepted an offer, or that the phone associated with the AP. |

The exact shipped runtime shell was exercised offline with mocked
autoconfig, config check, firewall, and daemon outcomes. Unavailable hotspot
config or Bluetooth address prevented the config check. Missing or rejected
DIO config prevented firewall open. An injected open failure prevented the
daemon wrapper. Passing those gates invoked the wrapper. These are control
flow checks. Actual QNX daemon startup, Bluetooth negotiation and network
reachability need a capture from the trial.

Use **Collect Wireless Evidence** during the same boot after attempting
pairing. The first useful records are `state.txt` and `runtime-tail.txt`.
Runtime logs can contain device identifiers. The audit made no package or
runtime changes.
