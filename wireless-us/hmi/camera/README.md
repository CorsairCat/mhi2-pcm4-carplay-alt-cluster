# Returning to CarPlay after a camera interruption

This directory is opt-in. It does not change the stock camera, parking sensors,
audio, or the default build of any region. The Java 1.4 helper owns the two
delayed decisions. The regional HMI retains all access to vehicle interfaces.

## Host replay

Run from the repository root with a JDK. The test uses a synthetic clock.
No vehicle input, vendor JAR or network connection is required.

```sh
src=wireless-us/hmi/camera
out=$(mktemp -d)
javac -d "$out" "$src/Pcm4acCameraReturn.java" "$src/Pcm4acCameraReturnTest.java"
java -Xverify:all -cp "$out" local.pcm4.Pcm4acCameraReturnTest
```

## Adapter contract

1. Observe an actual camera interruption of CarPlay while the phone owns
   SCREEN. Record the active device object, session key and entry timestamp.
   Ignore other application transitions. Cancel any older job on camera
   re-entry, deactivation, user selection or a change of device or session.
2. Wait for the stock release callback and a clear restriction. If the phone
   already owns SCREEN, let the normal return finish. Create one helper per
   interruption with the original identity and the time of release. Keep
   initial UI handling in the port. USB and lost-control sessions on JP leave
   the initial return to PCM.
3. At 2800 ms sample the main video state outside the dispatcher. On the
   dispatcher re-read the active device, session, current page, ownership and
   restrictions. Reject any superseded job. Pass the same nonempty evidence
   string only for a verified, still-current main stream loss. Pass null or
   cancel if the evidence disappeared or a new SETUP arrived.
4. Only RELEASE_SCREEN permits one stock screen-only release. Only REQUEST_UI
   permits a subsequent UI request after another sample about 450 ms later.
   STOP is terminal. Never synthesize MEDIA, select an audio source, write a
   model value or alter an active camera constraint. A new callback must not
   rearm an old cycle.

The optional `mainEvent` reader accepts a newline-terminated, space-separated
record with five decimal fields. The receiver process ID and generation are
positive. The event time uses the same millisecond clock as entry and release.
Transport is 0 for USB and 1 for wireless. Event 1 denotes main-only teardown
while the auxiliary session continues. Event 2 denotes main SETUP. Other
events cancel recovery. Keep the entire record as the evidence token so a
second receiver generation cannot reuse the first one's retry.

## Optional JP P1102 integration

`jp1102.patch` adapts the source in [#43](https://github.com/CorsairCat/mhi2-pcm4-carplay-alt-cluster/pull/43)
at `d86130f`. Start from a disposable checkout combining that revision with
this directory. The JP port supplies the observer, receiver record, session
checks and validated SCREEN release. The patch replaces its inline decision
code and includes the helper in the JP build. It does not add another observer
or timer. Leave the patch unapplied on other profiles.

With the private lab inputs and environment described in the JP port README,
run the following at the checkout root.

```sh
git apply --check wireless-us/hmi/camera/jp1102.patch
git apply wireless-us/hmi/camera/jp1102.patch
python3 -B ports/jp1102/build_hmi.py
python3 -B ports/jp1102/test_hmi.py
```

The JP profile recognizes MyScreen 54 and TerminalMode 43. Other regions need
independent verification of the camera signal, page IDs, screen ownership,
receiver lifecycle and DSI operations before enabling an adapter.
