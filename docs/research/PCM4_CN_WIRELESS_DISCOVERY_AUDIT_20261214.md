# CN MU0815 wireless CarPlay discovery audit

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
