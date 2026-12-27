package local.pcm4;

import de.audi.app.terminalmode.device.TMDevice;

/**
 * 0.7.19: the cluster's audio source for a CarPlay session that starts without
 * an activation request (wireless).
 *
 * The stock TerminalModeBapCombi$ActiveDeviceStateListener tells the cluster
 * "source = CarPlay" (updateActiveSource 37, an empty station, no play
 * position, info state 9) only when the active device arrives in state
 * ACTIVATING. That happens when the HMI activates the device (wired:
 * ReadyForConnect.activate, then DeviceManager.confirmActivation). A wireless
 * session is connected by the phone: ReadyForConnect.connectionStateConnected
 * goes straight to ActivatingSubsystem while the device is not yet the
 * DeviceManager's current device, so nobody hears ACTIVATING; the first
 * notification is ACTIVE ("active device selected"). The cluster then never
 * switches to CarPlay and shows nothing, although every song is sent.
 *
 * PatchActivating calls activation(device) first thing in that stock method;
 * true jumps into the stock ACTIVATING block, so the cluster gets exactly the
 * stock messages. True at most once per session, only for a CarPlay device
 * that is ACTIVE without an ACTIVATING before it. A wired session (ACTIVATING
 * first) is left as stock. Never throws: any error means stock behaviour.
 */
public final class Pcm4acClusterSource {
    /** The stock ACTIVATING block ran (or was run by us) for the current session. */
    private static boolean sent;

    private Pcm4acClusterSource() {
    }

    /** Entry of TerminalModeBapCombi$ActiveDeviceStateListener.updateActiveDeviceState. */
    public static synchronized boolean activation(TMDevice device) {
        try {
            if (device == null) return false;
            if (device.connectionState().is(TMDevice.ConnectionState.ACTIVATING)) {
                sent = true;   // stock sends the source itself
                return false;
            }
            if (!device.isActive()) {
                if (sent) Pcm4acSmiProbe.clusterActivation("session ended");
                sent = false;
                return false;
            }
            if (sent || !device.isCarplayDevice()) return false;
            sent = true;
            Pcm4acSmiProbe.clusterActivation("source sent at active (no activating)");
            return true;
        } catch (Throwable error) {
            try {
                Pcm4acSmiProbe.clusterActivation("error=" + error.getClass().getName());
            } catch (Throwable ignored) {
                // Evidence is optional.
            }
            return false;
        }
    }

    /** Tests only. */
    static synchronized void reset() {
        sent = false;
    }
}
