Historical audit of r8-menu20-shell. The reproduced gaps are addressed by [r8-menu20-shell-fixes](PCM4_SHELL_SUPERVISOR_FIXES_20261101.md); the findings below describe the earlier candidate.

# Shell supervisor failure-path audit

Candidate audited: r8-menu20-shell. This is an audit of the existing candidate,
not a production patch. Source, compiled packages, PATCH payloads, flags and
recovery files were not changed. Vehicle execution remains unverified.

The prior test suite covered normal lifecycle, renderer crashes/hangs, static
pictures, incomplete/wrong-PID health, duplicate/stale locks, disable, owner loss
and the historical unset compatibility guard. It did not cover all failures in
the supervisor's own operations. This audit adds isolated host fault injection.

Evidence: `private/analysis/shell-supervisor-failure-audit-20261101/`.
The seven probes completed successfully as experiments; some explicitly assert
undesirable behavior to demonstrate reachable defects. They are not seven
robustness acceptance passes. Production polling is shortened in the fixtures.
No QNX binary or actual PCM was executed by these probes.

## Findings reproduced

| Injected failure | Observed result | Meaning |
| --- | --- | --- |
| TERM and KILL attempts both fail while child remains alive | Shell reaches wait and stays blocked; lock retained | Child shutdown is not bounded merely because TERM has a three-tick grace period. Signalling errors are ignored. No restart should occur until child exit is established. |
| sleep returns failure | Fifteen checks and all three launches can be exhausted in under one second | Timeout counters assume successful delays. Delay failure must cause an explicit controlled error rather than an accelerated recovery loop. |
| Health path is a FIFO with no writer | Shell blocks opening/reading it and never reaches timeout checks | Readability does not establish regular-file type or bounded reads. This is an injected invalid path, not evidence the real renderer normally creates FIFOs. |
| SIGKILL sent to supervisor | No cleanup trap; lock remains; no replacement supervisor | Agreed lifecycle limit, not an unexpected implementation behavior. A subsequent launch refuses the stale lock. |
| Supervisor log path cannot be opened (directory at that path) | Shell exits nonzero before child launch and removes lock on host shell | Controlled startup failure; actual QNX trap/redirect semantics still require target qualification. |
| Lifecycle echo commands return write errors | Healthy progress monitoring continues; ordinary stop removes lock | No set-e abort solely from those write failures; diagnostics may be unavailable. |
| Invalid parent arguments | Exit2 without acquiring lock or launching child | Expected argument gate. |

The signal-failure probe does not manufacture a real kernel-uninterruptible
process. It makes the shell's kill calls fail and keeps the fixture child alive,
which establishes the unbounded wait branch. Actual driver/kernel hangs can
remain unrecoverable even with improved shell handling.

## Crash, hang and expected exit are different

A normal renderer crash cannot directly corrupt shell memory: renderer and
supervisor are separate processes. It can indirectly expose shutdown/resource
handling errors. Shell supervision can also be externally terminated (SIGKILL,
OS/resource failures) or affected by an interpreter defect. These cannot be
ruled out by source review or host tests.

Known deliberate terminal conditions include invalid startup state, duplicate
or stale lock, failure to open the supervisor log, disabled/stopped state, owner
loss and exhausted renderer launches. The hook records the shell exit status;
there is no automatic supervisor replacement. An unexpectedly killed shell can
leave an orphan renderer: an operating renderer loop detects parent loss, while
a renderer already blocked inside a vendor call cannot perform that check.

The shell also has a short startup interval after lock acquisition and before
trap installation. A fatal signal in that interval can leave the lock behind.
This follows the same explicit restart requirement as an abrupt kill later.

## Required local handling, without adding another supervisor

1. Handle signal and termination failures explicitly. Confirm the child has
   exited before reaping/restarting. If exit cannot be established, retain
   ownership evidence and stop recovery; do not launch a competing renderer.
2. Treat failed polling/backoff sleep as an explicit supervisor error. Do not
   interpret rapid iterations as elapsed seconds.
3. Accept only the expected bounded regular health file; do not open an
   unexpected special file. A file-type check alone still has a replacement race;
   assess the trusted-writer assumption and target filesystem before claiming
   completely nonblocking shell I/O.

These are local error-handling corrections. They do not require automatic
supervisor restart, a native supervisor, an extra ownership port or a second
watchdog. They have not been applied to PATCH during this audit.
