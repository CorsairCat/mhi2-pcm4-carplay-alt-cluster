package local.pcm4;

import de.audi.app.terminalmode.device.TMDevice;
import de.audi.app.terminalmode.device.TMDeviceControl;
import de.audi.atip.utils.statemachine.StateMachine;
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
 *  - the stock new-device popup is not shown for a wireless CarPlay phone;
 *  - AutomaticDeviceActivator does not deactivate a wireless CarPlay phone.
 * Every entry point catches Throwable and falls back to stock behaviour.
 */
public final class CnWirelessFix {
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
    private static final Hashtable pending = new Hashtable();

    private CnWirelessFix() {
    }

    /** SmartphoneIntegrationDSIListener.updateDiscoveredDevices, before dispatch. */
    public static void devices(Device[] devices) {
        try {
            if (devices == null) return;
            for (int i = 0; i < devices.length; i++) {
                Device device = devices[i];
                if (device != null && device.deviceAddress != null && device.deviceAddress.length() > 0
                        && device.connectionType == WLAN && (device.connectionMethod & CARPLAY_METHODS) != 0
                        && (wireless.size() < MAX_ADDRESSES || wireless.containsKey(device.deviceAddress))) {
                    if (wireless.put(device.deviceAddress, Boolean.TRUE) == null) {
                        note("wireless CarPlay device " + CnSmiProbe.address(device.deviceAddress));
                    }
                }
            }
        } catch (Throwable ignored) {
            // Without the map every hook keeps stock behaviour.
        }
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
                machines.put(control, machine);
                if (dropsConnected(current)) {
                    pending.put(control, value);
                    note("dsi-state " + state + " in " + current + " held for ReadyForConnect");
                } else if (state == DSI_STARTED && current.equals("ReadyForConnect")) {
                    note("dsi-state 2 in ReadyForConnect; replaying CONNECTED first");
                    machine.sendMessage(MSG_CONNECTED);
                } else {
                    note("dsi-state " + state + " in " + current);
                }
            } else {
                live.remove(control);
                pending.remove(control);
                note("dsi-state " + state + " in " + current + "; SI session not live");
            }
        } catch (Throwable error) {
            note("observe failed " + error.getClass().getName());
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

    /** Entry of NewDeviceHMIHandler.readyForActivation. True: skip the stock popup. */
    public static boolean skipPopup(TMDevice device) {
        if (!isWireless(device)) return false;
        note("new-device popup suppressed for wireless CarPlay");
        return true;
    }

    /** Replaces deactivateDevice() in AutomaticDeviceActivator's readyForActivation handlers. */
    public static void autoDeactivate(TMDeviceControl control) {
        if (isWireless(control)) {
            note("automatic deactivateDevice skipped for wireless CarPlay");
            return;
        }
        control.deactivateDevice();
    }

    /** Entry of TMDeviceControl.deactivateDevice: who still deactivates a wireless phone. */
    public static void deactivating(TMDeviceControl control) {
        try {
            if (!isWireless(control)) return;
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
        CnSmiProbe.fix(text);
    }
}
