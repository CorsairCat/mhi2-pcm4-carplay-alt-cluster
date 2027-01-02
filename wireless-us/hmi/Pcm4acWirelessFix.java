package local.pcm4;

import de.audi.app.terminalmode.device.TMDevice;
import de.audi.app.terminalmode.device.TMDeviceControl;
import de.audi.atip.utils.statemachine.StateMachine;
import java.io.File;
import java.io.FileOutputStream;
import java.util.Hashtable;
import org.dsi.ifc.smartphoneintegration.Device;

/**
 * CN MU0815 HMI transition fixes for a wireless (WLAN) CarPlay phone that SI
 * admits on the wireless daemon's ACTIVATE, after the Audi MHI2Q
 * TransportDevicePolicy. Wired devices never reach any of this: every entry
 * point returns to stock behaviour unless the TMDevice's address was
 * published by SI with connectionType WLAN and a CarPlay method.
 *
 * Stock TMDeviceControl only turns DSI CONNECTED into ActivatingSubsystem
 * (and so CarPlayDSIManager.activate / startService) from ReadyForConnect or
 * Connecting. CONNECTED arriving during the discovery debounce is dropped,
 * and the new-device popup or AutomaticDeviceActivator can call
 * deactivateDevice(), which sends DSI disconnectDevice to SI and tears the
 * admitted child down. Here:
 *  - CONNECTED/STARTED dropped by a non-connecting state is replayed when the
 *    device enters ReadyForConnect, while SI still reports it live;
 *  - STARTED while in ReadyForConnect is preceded by a replayed CONNECTED;
 *  - ReadyForConnect.activate resumes a live SI session instead of Connecting;
 *  - the stock new-device popup is shown as for USB (only while the phone's
 *    accept state is INITIAL); a Native, Decline or close answer is handed
 *    to SI as a refusal so the car stops re-admitting the phone;
 *  - AutomaticDeviceActivator does not deactivate a wireless CarPlay phone;
 *  - 0.6.12: while the stock popup or its disclaimer waits for the user,
 *    CONNECTED/STARTED stay held in ReadyForConnect and are replayed when
 *    Accept (or Smartphone with an earlier accepted disclaimer) calls
 *    activateDevice. Stock otherwise moves the phone to ACTIVATING, and
 *    NewDeviceHMIHandler closes the disclaimer as "device removed".
 * Every entry point catches Throwable and falls back to stock behaviour.
 */
public final class Pcm4acWirelessFix {
    static final int WLAN = 2;
    static final int CARPLAY_METHODS = 6;
    static final int DSI_CONNECTED = 1;
    static final int DSI_STARTED = 2;
    /* TMDeviceControl.setConnectionStateByDSIState: DSI 1 -> message 5, DSI 2 -> 6. */
    static final int MSG_CONNECTED = 5;
    static final int MSG_STARTED = 6;
    private static final int MAX_ADDRESSES = 64;

    private static final Hashtable wireless = new Hashtable();
    private static final Hashtable machines = new Hashtable();
    private static final Hashtable live = new Hashtable();
    /** rc5: wireless controls whose SI session went live and has since ended. */
    private static final Hashtable ended = new Hashtable();
    private static final Hashtable pending = new Hashtable();
    /** Addresses whose stock popup was left on screen and not yet answered (0.6.12). */
    private static final Hashtable asking = new Hashtable();
    /** A user who never answers (popup lost) gets the 0.6.11 behaviour after this. */
    static final long ASK_HOLD_MS = 300000L;

    private Pcm4acWirelessFix() {
    }

    /** SmartphoneIntegrationDSIListener.updateDiscoveredDevices, before dispatch. */
    public static void devices(Device[] devices) {
        try {
            if (devices == null) return;
            // r6: the wireless CarPlay devices in SI's latest list (staleGone).
            Hashtable now = new Hashtable();
            for (int i = 0; i < devices.length; i++) {
                Device device = devices[i];
                if (device != null && device.deviceAddress != null && device.deviceAddress.length() > 0
                        && device.connectionType == WLAN && (device.connectionMethod & CARPLAY_METHODS) != 0
                        && now.size() < MAX_ADDRESSES) {
                    now.put(device.deviceAddress, Boolean.TRUE);
                }
            }
            listed = now;
            for (int i = 0; i < devices.length; i++) {
                Device device = devices[i];
                if (device != null && device.deviceAddress != null && device.deviceAddress.length() > 0
                        && device.connectionType == WLAN && (device.connectionMethod & CARPLAY_METHODS) != 0
                        && (wireless.size() < MAX_ADDRESSES || wireless.containsKey(device.deviceAddress))) {
                    if (wireless.put(device.deviceAddress, Boolean.TRUE) == null) {
                        note("wireless CarPlay device " + Pcm4acSmiProbe.address(device.deviceAddress));
                    }
                }
            }
        } catch (Throwable ignored) {
            // Without the map every hook keeps stock behaviour.
        }
    }

    /** Wireless CarPlay addresses in the most recent SI device list. */
    private static volatile Hashtable listed = new Hashtable();

    static boolean isListed(String address) {
        return address != null && listed.containsKey(address);
    }

    static boolean isWirelessAddress(String address) {
        return address != null && wireless.containsKey(address);
    }

    static boolean isWireless(TMDevice device) {
        try {
            return device != null && device.isCarplayDevice() && device.getUniqueID() != null
                && isWirelessAddress(device.getUniqueID().address);
        } catch (Throwable error) {
            return false;
        }
    }

    static boolean isWireless(TMDeviceControl control) {
        try {
            return control != null && isWireless(control.getTmDevice());
        } catch (Throwable error) {
            return false;
        }
    }

    static String stateName(StateMachine machine) {
        try {
            Object state = machine.getCurrentState();
            if (state == null) return "";
            String name = state.getClass().getName();
            return name.substring(name.lastIndexOf('$') + 1);
        } catch (Throwable error) {
            return "";
        }
    }

    /** States whose stock handlers ignore connectionStateConnected but can still reach ReadyForConnect. */
    static boolean dropsConnected(String state) {
        return state.length() == 0 || state.equals("NotDiscoveredState") || state.equals("NotSupportedState")
            || state.equals("DiscoveredPhoneCallActiveState") || state.equals("DiscoveredState");
    }

    /** Entry of TMDeviceControl.setConnectionStateByDSIState; the stock switch still runs afterwards. */
    public static void observe(TMDeviceControl control, StateMachine machine, int state) {
        try {
            if (control == null || machine == null || !isWireless(control)) return;
            String current = stateName(machine);
            if (state == DSI_CONNECTED || state == DSI_STARTED) {
                Integer value = new Integer(state);
                live.put(control, value);
                ended.remove(control);
                machines.put(control, machine);
                session(control, true);
                if (dropsConnected(current)) {
                    pending.put(control, value);
                    note("dsi-state " + state + " in " + current + " held for ReadyForConnect");
                } else if (current.equals("ReadyForConnect") && awaitingUser(control)) {
                    note("dsi-state " + state + " in ReadyForConnect held until the popup is answered");
                } else if (state == DSI_STARTED && current.equals("ReadyForConnect")) {
                    note("dsi-state 2 in ReadyForConnect; replaying CONNECTED first");
                    machine.sendMessage(MSG_CONNECTED);
                } else {
                    note("dsi-state " + state + " in " + current);
                }
            } else {
                if (live.remove(control) != null) ended.put(control, Boolean.TRUE);
                pending.remove(control);
                session(control, false);
                note("dsi-state " + state + " in " + current + "; SI session not live");
            }
        } catch (Throwable error) {
            note("observe failed " + error.getClass().getName());
        }
    }

    /** r6: tell the Bluetooth probe which phone has a live wireless session (evidence only). */
    static void session(TMDeviceControl control, boolean live) {
        try {
            String address = control.getTmDevice().getUniqueID().address;
            Pcm4acBluetoothProbe.session(macKey(address), live);
        } catch (Throwable ignored) {
            // Evidence is optional.
        }
    }

    /** Entry of Busy.deviceNotDiscovered (Connecting, ActivatingSubsystem, Active and
     * TearingDown inherit or defer to it). True: drop the message.
     *
     * After a drop SI reports the device list with the phone and, 30-50 ms later,
     * without it. Auto-activation runs in that gap, so the "gone" message reaches
     * Connecting, which defers it. It is replayed when the phone has reconnected
     * and ActivatingSubsystem is entered; stock then tears the new session's HMI
     * side down (CleaningUpAndDetaching, NotDiscovered) and the main display never
     * switches to CarPlay although the session runs (log_A20r5). While SI reports
     * the session CONNECTED or STARTED and its latest device list (log: 113.7 s,
     * after the empty one at 109.8 s) still has the phone, the message is stale.
     * A real loss empties the list first, so it is never dropped. */
    public static boolean staleGone(TMDeviceControl control) {
        try {
            if (!isWireless(control) || live.get(control) == null) return false;
            if (!isListed(control.getTmDevice().getUniqueID().address)) return false;
            StateMachine machine = (StateMachine) machines.get(control);
            note("stale device-gone dropped in " + (machine == null ? "?" : stateName(machine))
                + " (SI session live, phone in the device list)");
            return true;
        } catch (Throwable error) {
            return false;
        }
    }

    /** True while the stock popup or disclaimer for this wireless phone is
     * unanswered: accept state INITIAL (popup) or TM_SELECTED (disclaimer).
     * Both Accept paths set DISCLAIMER_ACCEPTED before activateDevice, so
     * the hold has already lifted when resumeLive replays the session. */
    static boolean awaitingUser(TMDeviceControl control) {
        try {
            if (!isWireless(control)) return false;
            TMDevice device = control.getTmDevice();
            String address = device.getUniqueID().address;
            Long since = (Long) asking.get(address);
            if (since == null) return false;
            TMDevice.UserAcceptState state = device.userAcceptState();
            boolean open = state != null && (state.is(TMDevice.UserAcceptState.INITIAL)
                || state.is(TMDevice.UserAcceptState.TM_SELECTED));
            if (!open) {
                asking.remove(address);
                popupMarker();
                return false;
            }
            if (System.currentTimeMillis() - since.longValue() > ASK_HOLD_MS) {
                asking.remove(address);
                popupMarker();
                note("popup unanswered for " + (ASK_HOLD_MS / 1000) + " s; session no longer held");
                return false;
            }
            return true;
        } catch (Throwable error) {
            return false;
        }
    }

    static void answered(TMDeviceControl control, String how) {
        try {
            if (asking.remove(control.getTmDevice().getUniqueID().address) != null) {
                popupMarker();
                note("popup answered (" + how + ", " + control.getTmDevice().userAcceptState() + ")");
            }
        } catch (Throwable ignored) {
            // Evidence is optional.
        }
    }

    /** Entry of ReadyForConnect.connectionStateConnected. True: drop it (stock
     * would enter ActivatingSubsystem, set ACTIVATING and close the open
     * popup or disclaimer); the live session is resumed on Accept. */
    public static boolean holdConnected(TMDeviceControl control) {
        try {
            if (!awaitingUser(control)) return false;
            note("connectionStateConnected held: popup or disclaimer still open");
            return true;
        } catch (Throwable error) {
            return false;
        }
    }

    /** Entry of ReadyForConnect.enter: replay a CONNECTED/STARTED the previous state dropped. */
    public static void readyEntered(TMDeviceControl control) {
        try {
            if (control == null) return;
            Integer held = (Integer) pending.remove(control);
            if (held == null) return;
            Integer now = (Integer) live.get(control);
            StateMachine machine = (StateMachine) machines.get(control);
            if (now == null || machine == null) {
                note("held dsi-state " + held + " expired before ReadyForConnect");
                return;
            }
            if (awaitingUser(control)) {
                note("ReadyForConnect: held dsi-state " + now + " kept until the popup is answered");
                return;
            }
            note("ReadyForConnect: replaying CONNECTED" + (now.intValue() == DSI_STARTED ? " and STARTED" : ""));
            machine.sendMessage(MSG_CONNECTED);
            if (now.intValue() == DSI_STARTED) machine.sendMessage(MSG_STARTED);
        } catch (Throwable error) {
            note("readyEntered failed " + error.getClass().getName());
        }
    }

    /** Entry of ReadyForConnect.activate. True: handled, skip stock Connecting. */
    public static boolean resumeLive(TMDeviceControl control) {
        try {
            if (!isWireless(control)) return false;
            Integer now = (Integer) live.get(control);
            StateMachine machine = (StateMachine) machines.get(control);
            if (now == null || machine == null) {
                note("activate: no live SI session, stock Connecting");
                return false;
            }
            pending.remove(control);
            answered(control, "activate");
            note("activate while SI session live; resuming without connectDevice");
            machine.sendMessage(MSG_CONNECTED);
            if (now.intValue() == DSI_STARTED) machine.sendMessage(MSG_STARTED);
            return true;
        } catch (Throwable error) {
            return false;
        }
    }

    /** Wireless CarPlay: phone Wi-Fi join, AirPlay /info, pair-verify and SETUP all
     * happen between CONNECTED and STARTED. Stock waits 10 s, sized for USB. */
    static final long WIRELESS_ACTIVATION_MS = 30000L;

    /** Replaces the ACTIVATING_SUBSYSTEM_TIMEOUT delay in ActivatingSubsystem.enter. */
    public static long activationTimeout(long stock, TMDeviceControl control) {
        try {
            if (!isWireless(control) || stock >= WIRELESS_ACTIVATION_MS) return stock;
            note("activation timeout " + stock + " -> " + WIRELESS_ACTIVATION_MS + " ms for wireless CarPlay");
            return WIRELESS_ACTIVATION_MS;
        } catch (Throwable error) {
            return stock;
        }
    }

    /** SI's phone policy (si_policy.c): last_used=, known= and denied= lines keyed "bt:AA:BB:..". */
    static final File POLICY = new File("/mnt/persist/pcm4-wireless/wireless_policy.conf");

    /** Entry of NewDeviceHMIHandler.readyForActivation. True skips the stock popup.
     * A12-A16 always skipped it and A17 always showed it. The stock HMI never
     * stores the answer for a wireless phone, so A17/A18 asked again on every
     * boot. A20 skips it only for a phone SI has already connected (known or
     * last used, not denied, automatic connection on); a new phone still gets
     * the confirmation. */
    public static boolean skipPopup(TMDevice device) {
        try {
            if (!isWireless(device)) return false;
            String address = device.getUniqueID().address;
            int known = knownPhone(address, readPolicy());
            if (known == KNOWN) {
                if (asking.remove(address) != null) popupMarker();
                note("new-device popup skipped: phone already connected wirelessly before");
                return true;
            }
            asking.put(address, new Long(System.currentTimeMillis()));
            popupMarker();
            note("new-device popup left to stock for wireless CarPlay (" + KNOWN_TEXT[known] + "), state "
                + device.userAcceptState());
        } catch (Throwable ignored) {
            // Any doubt keeps the stock popup.
        }
        return false;
    }

    static final int UNKNOWN = 0, KNOWN = 1, DENIED = 2, NO_AUTO = 3, NO_POLICY = 4;
    static final String[] KNOWN_TEXT = { "new phone", "known", "denied", "automatic connection off", "no policy" };

    static String readPolicy() {
        try {
            if (!POLICY.isFile() || POLICY.length() > 16384) return null;
            java.io.FileInputStream in = new java.io.FileInputStream(POLICY);
            try {
                byte[] data = new byte[(int)POLICY.length()];
                int n = 0;
                while (n < data.length) {
                    int r = in.read(data, n, data.length - n);
                    if (r < 0) break;
                    n += r;
                }
                return new String(data, 0, n, "US-ASCII");
            } finally {
                in.close();
            }
        } catch (Throwable error) {
            return null;
        }
    }

    /** "bt:aa-bb..", "AA:BB.." -> "AABBCCDDEEFF"; null unless 12 hex digits. */
    static String macKey(String value) {
        if (value == null) return null;
        String v = value.trim();
        int colon = v.indexOf(':');
        if (colon > 0 && colon < 6 && v.length() - colon - 1 == 17) v = v.substring(colon + 1);
        StringBuffer b = new StringBuffer(12);
        for (int i = 0; i < v.length(); i++) {
            char c = Character.toUpperCase(v.charAt(i));
            if ("0123456789ABCDEF".indexOf(c) >= 0) b.append(c);
            else if (c != ':' && c != '-') return null;
        }
        return b.length() == 12 ? b.toString() : null;
    }

    static int knownPhone(String address, String policy) {
        if (policy == null) return NO_POLICY;
        String key = macKey(address);
        if (key == null) return UNKNOWN;
        boolean known = false, denied = false, auto = true, wireless = true;
        int start = 0;
        while (start < policy.length()) {
            int end = policy.indexOf('\n', start);
            if (end < 0) end = policy.length();
            String line = policy.substring(start, end).trim();
            start = end + 1;
            int eq = line.indexOf('=');
            if (eq <= 0) continue;
            String name = line.substring(0, eq), value = line.substring(eq + 1).trim();
            if (name.equals("auto")) auto = !value.equals("0");
            else if (name.equals("wireless")) wireless = !value.equals("0");
            else if (key.equals(macKey(value))) {
                if (name.equals("denied")) denied = true;
                else if (name.equals("known") || name.equals("last_used")) known = true;
            }
        }
        if (denied) return DENIED;
        if (!known) return UNKNOWN;
        return auto && wireless ? KNOWN : NO_AUTO;
    }

    /** Read by SI's controller (consume_hmi_refusal in si_controller.c). */
    static final String REFUSAL = "/tmp/pcm4-wireless-refusal";

    /** The popup's Native, Decline and close answers set NATIVE_SELECTED or
     * NATIVE right before deactivateDevice(). */
    static boolean refused(TMDevice device) {
        TMDevice.UserAcceptState state = device.userAcceptState();
        return state != null && (state.is(TMDevice.UserAcceptState.NATIVE_SELECTED)
            || state.is(TMDevice.UserAcceptState.NATIVE));
    }

    static String refusalText(String address, boolean store) {
        return "perm=" + (store ? "1" : "0") + "\naddress=" + (address == null ? "" : address) + "\n";
    }

    /** 0.8.0-rc2: read by the daemon (coordinator.rs PopupMarker). Present,
     * with the phone's address, while the stock popup or disclaimer for a
     * wireless phone is open; deleted when it is answered or let go. */
    static final String POPUP = "/tmp/pcm4-wireless-popup";

    static void popupMarker() {
        try {
            File target = new File(POPUP);
            if (asking.isEmpty()) {
                if (target.exists() && !target.delete()) note("popup marker not removed");
                return;
            }
            String address = (String) asking.keys().nextElement();
            write(target, "address=" + (address == null ? "" : address) + "\n");
        } catch (Throwable error) {
            note("popup marker not written " + error.getClass().getName());
        }
    }

    /** Write .tmp, then rename. File.renameTo fails on the unit's j9 (A18/A20),
     * so fall back to one in-place write; before 0.8.0-rc2 the refusal was
     * dropped there and never reached SI. */
    static void write(File target, String text) throws java.io.IOException {
        byte[] bytes = text.getBytes("US-ASCII");
        File temporary = new File(target.getPath() + ".tmp");
        FileOutputStream out = new FileOutputStream(temporary);
        try {
            out.write(bytes);
        } finally {
            out.close();
        }
        target.delete();
        if (temporary.renameTo(target)) return;
        temporary.delete();
        out = new FileOutputStream(target);
        try {
            out.write(bytes);
        } finally {
            out.close();
        }
    }

    static void refuse(TMDevice device) {
        try {
            boolean store = device.isStoreUserAcceptState();
            String address = device.getUniqueID() == null ? null : device.getUniqueID().address;
            write(new File(REFUSAL), refusalText(address, store));
            note("popup refusal handed to SI (" + (store ? "saved" : "this trip") + ")");
        } catch (Throwable error) {
            note("popup refusal not handed to SI " + error.getClass().getName());
        }
    }

    /** rc5: let stock deactivate a wireless entry? Only after its session ended. */
    static boolean releaseEnded(boolean wasEnded, boolean isLive, boolean isPending) {
        return wasEnded && !isLive && !isPending;
    }

    /** rc5 evidence: connection type and the address digest the dsi lines print. */
    static String describe(TMDeviceControl control) {
        try {
            String address = control.getTmDevice().getUniqueID().address;
            StateMachine machine = (StateMachine) machines.get(control);
            return "[addr=" + Pcm4acSmiProbe.address(address) + (machine == null ? "" : " state=" + stateName(machine)) + "]";
        } catch (Throwable error) {
            return "[?]";
        }
    }

    /** Replaces deactivateDevice() in AutomaticDeviceActivator's readyForActivation handlers.
     * A wireless phone is kept while it is being admitted (no session yet) or while its
     * session is live: stock deactivation there sent disconnectDevice to SI and tore the
     * admitted session down. rc5: once its session has ended, stock deactivation runs.
     * Kept active, the ended entry held the HMI's active-phone slot, so a cable plugged
     * in during wireless CarPlay started wired CarPlay in SI with no CarPlay screen or
     * icon (MU1101 0.8.5-rc4 boot 3, 71.7 s). */
    public static void autoDeactivate(TMDeviceControl control) {
        if (isWireless(control)) {
            if (releaseEnded(ended.get(control) != null, live.get(control) != null, pending.get(control) != null)) {
                ended.remove(control);
                note("automatic deactivateDevice for ended wireless CarPlay " + describe(control) + " (stock)");
                control.deactivateDevice();
                return;
            }
            note("automatic deactivateDevice skipped for wireless CarPlay " + describe(control));
            return;
        }
        note("automatic deactivateDevice " + describe(control) + " (stock)");
        if (bootWired(control)) return;
        control.deactivateDevice();
    }

    /** 0.7.15: a phone plugged in at start-up gets wired CarPlay. During the
     *  stock 20 s last-mode window (LastModeTracker) a ready device that is not
     *  the saved one is deactivated, which makes a USB iPhone an iPod, and is
     *  activated at 20 s only if no other phone came up first; with wireless
     *  CarPlay as the saved phone the cable lost. Here a USB CarPlay iPhone
     *  (disclaimer accepted or auto-connect, as stock checked) is activated at
     *  once instead; the SI adapter then hands an already starting wireless
     *  session over to it. The window ends as soon as any phone is active, so
     *  a phone plugged in during running wireless CarPlay is not affected.
     *  Only the LastModeTracker caller; any error keeps the stock call. */
    static boolean bootWired(TMDeviceControl control) {
        try {
            TMDevice device = control.getTmDevice();
            if (device == null || !device.isCarplayDevice() || isWireless(device)) return false;
            StackTraceElement[] stack = new Throwable().getStackTrace();
            boolean tracker = false;
            for (int i = 0; i < stack.length && i < 5; i++)
                if (stack[i].getClassName().endsWith("AutomaticDeviceActivator$LastModeTracker")) tracker = true;
            if (!tracker) return false;
            control.activateDevice();
            note("start-up: USB CarPlay iPhone activated (wired first)");
            return true;
        } catch (Throwable error) {
            return false;
        }
    }

    /** Entry of TMDeviceControl.deactivateDevice: who still deactivates a wireless phone. */
    public static void deactivating(TMDeviceControl control) {
        try {
            if (!isWireless(control)) return;
            answered(control, "deactivate");
            if (refused(control.getTmDevice())) refuse(control.getTmDevice());
            String caller = "";
            try {
                StackTraceElement[] stack = new Throwable().getStackTrace();
                for (int i = 2; i < stack.length && i < 5; i++) caller += " <- " + stack[i].getClassName() + "." + stack[i].getMethodName();
            } catch (Throwable ignored) {
                caller = " (no stack)";
            }
            note("deactivateDevice" + caller);
        } catch (Throwable ignored) {
            // Evidence is optional.
        }
    }

    /** Entry of AbstractDSISmartphoneManager.dsiAvailable / dsiUnavailable. */
    public static void dsi(Object manager, boolean available) {
        try {
            if (manager != null && manager.getClass().getName().indexOf("CarPlay") >= 0) {
                note("CarPlay DSI " + (available ? "available" : "unavailable"));
            }
        } catch (Throwable ignored) {
            // Evidence is optional.
        }
    }

    /** Entry of SmartphoneManager.updateDSIState: true queues the StartService command. */
    public static void updateDsiState(Object manager, boolean start) {
        try {
            note("updateDSIState " + start + " " + manager);
        } catch (Throwable ignored) {
            // Evidence is optional.
        }
    }

    private static void note(String text) {
        Pcm4acSmiProbe.fix(text);
    }
}
