package local.pcm4;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.util.HashMap;
import java.util.Iterator;
import java.util.Map;
import org.dsi.ifc.base.DSIBase;
import org.dsi.ifc.base.DSIListener;
import org.dsi.ifc.bluetooth.ReconnectInfo;
import org.dsi.ifc.bluetooth.TrustedDevice;

/**
 * Observes the stock DSI trusted-device notification on CN MU0815 and asks
 * the wireless daemon for one bounded CarPlay probe when a phone newly bonds
 * or reconnects over ordinary Bluetooth.
 *
 * The A9 hook in the Bluetooth app's BluetoothDSIListener never ran on the
 * car (no pcm4-bt-callback.log through A15). The terminalmode app's
 * BTDSIController, whose hooks do load, is a DSIBluetooth listener too but
 * subscribes only to BTSTATE, so it is also subscribed to TRUSTEDDEVICES
 * through {@link #subscribe}. Both paths feed the same observer, so a list
 * delivered twice raises no second probe.
 */
public final class Pcm4acBluetoothProbe {
    private static final long COOLDOWN_MS = 20000L;
    /** DSIBluetooth.ATTR_TRUSTEDDEVICES. */
    static final int TRUSTED_DEVICES = 6;
    private static final File ENABLED = new File("/mnt/app/root/pcm4-wireless/pcm4ac-hmi-callback");
    /* 0.7.0: the same switch under its pre-0.7.0 name, for an install whose wireless
     * build is still older (an upgrade that stopped after the wired step). */
    private static final File LEGACY = new File("/mnt/app/root/pcm4-wireless/cn-hmi-callback");

    private static boolean enabled() {
        return ENABLED.isFile() || LEGACY.isFile();
    }
    private static final File ACTIVE = new File("/ramdisk/var/run/pcm4-wireless/active");
    private static final File RESETTING = new File("/mnt/persist/pcm4-wireless/resetting");
    private static final File PROBE = new File("/tmp/carplay_bt_probe");
    private static final File LOG = new File("/tmp/pcm4-bt-callback.log");
    /** r6: read by the wireless daemon; the phone was deleted from the PCM's device list. */
    private static final File FORGET = new File("/tmp/carplay_bt_forget");
    /** DSIBluetooth.ATTR_RECONNECTINDICATOR. */
    static final int RECONNECT_INDICATOR = 10;
    /** r6 evidence: address -> Integer active service mask, and a small stable number per phone. */
    private final Map masks = new HashMap();
    private final Map numbers = new HashMap();
    private Map bonded;
    private int forgetSequence;
    private String sessionPhone;
    /** Bluetooth must have been ON this long before a missing phone counts as deleted. */
    static final long FORGET_SETTLE_MS = 10000L;
    long onSince = -1;

    /** "AA:BB:CC:DD:EE:FF" -> "AABBCCDDEEFF". */
    static String strip(String address) {
        StringBuffer b = new StringBuffer(12);
        for (int i = 0; i < address.length(); i++) if (address.charAt(i) != ':') b.append(address.charAt(i));
        return b.toString();
    }

    /** Entry of terminalmode BTDSIController.updateBTState. While Bluetooth is not ON the
     * bonded list may be delivered empty, which is not a deletion. */
    public static void btState(int state, int valid) {
        try {
            long now = System.currentTimeMillis();
            synchronized (INSTANCE) {
                if (valid == 1 && state == 0) {
                    if (INSTANCE.onSince < 0) INSTANCE.onSince = now;
                } else {
                    INSTANCE.onSince = -1;
                }
            }
            if (enabled()) log(now, "Bluetooth state=" + state + " valid=" + valid);
        } catch (Throwable ignored) {
            // Evidence is optional.
        }
    }

    boolean settled(long now) {
        return onSince >= 0 && now >= onSince && now - onSince >= FORGET_SETTLE_MS;
    }
    private static final Pcm4acBluetoothProbe INSTANCE = new Pcm4acBluetoothProbe();

    private Map peers;
    private final Map cooldown = new HashMap();
    private int sequence;
    private boolean called;

    static {
        // Distinguish "patched listener never loaded" from "never invoked".
        try {
            if (enabled()) log(System.currentTimeMillis(), "callback class loaded");
        } catch (Throwable ignored) {
            // Evidence is optional.
        }
    }

    static final class Event {
        final String address;
        final String reason;

        Event(String address, String reason) {
            this.address = address;
            this.reason = reason;
        }
    }

    /** Called at entry of terminalmode BTDSIController.addDSIService. */
    public static void subscribe(DSIBase base, DSIListener listener) {
        try {
            if (base == null || !enabled()) return;
            // 0.6.13: never subscribe on the stock startup path (addDSIService).
            // Our own thread asks once HMI startup has finished (Pcm4acSmiProbe.awaitStartup).
            Thread later = new Thread(new Later(base, listener), "pcm4-bt-subscribe");
            later.setDaemon(true);
            later.start();
        } catch (Throwable ignored) {
            // Keep the stock DSI registration independent of the optional trial.
        }
    }

    /** 0.6.13: the Bluetooth subscription, after HMI startup, on its own thread. */
    static final class Later implements Runnable {
        private final DSIBase base;
        private final DSIListener listener;

        Later(DSIBase base, DSIListener listener) {
            this.base = base;
            this.listener = listener;
        }

        public void run() {
            try {
                if (!Pcm4acSmiProbe.awaitStartup("Bluetooth subscription")) return;
                log(System.currentTimeMillis(), request(base, listener)
                        ? "trusted-device notification requested via terminalmode"
                        : "trusted-device notification request failed");
                // 0.6.16: the pairing window sets the accessible mode through this service.
                Pcm4acPairWindow.bluetooth(base);
            } catch (Throwable ignored) {
                // Evidence is optional; the stock DSI path is not involved here.
            }
        }
    }

    /** DSIBluetooth.ATTR_USERFRIENDLYNAME: the PCM's Bluetooth name, the car's CarPlay name. */
    static final int USER_FRIENDLY_NAME = 9;

    static boolean request(DSIBase base, DSIListener listener) {
        if (base == null || listener == null) return false;
        try {
            base.setNotification(TRUSTED_DEVICES, listener);
        } catch (Throwable error) {
            return false;
        }
        // A18 on the car: Pcm4acVehicleData's own DSIBluetooth listener never got the
        // name, like the Bluetooth app hooks before A17. Ask through terminalmode.
        try {
            base.setNotification(USER_FRIENDLY_NAME, listener);
            log(System.currentTimeMillis(), "Bluetooth name notification requested via terminalmode");
        } catch (Throwable error) {
            log(System.currentTimeMillis(), "Bluetooth name notification request failed");
        }
        // 0.6.16: the stock accessible mode (visible or not), restored after a pairing window.
        try {
            base.setNotification(Pcm4acPairWindow.ATTR_ACCESSIBLEMODE, listener);
        } catch (Throwable error) {
            log(System.currentTimeMillis(), "accessible-mode notification request failed");
        }
        // r6 evidence: is the PCM trying to reconnect profiles during a session?
        try {
            base.setNotification(RECONNECT_INDICATOR, listener);
        } catch (Throwable error) {
            log(System.currentTimeMillis(), "reconnect-indicator notification request failed");
        }
        return true;
    }

    /** Entry of terminalmode BTDSIController.updateReconnectIndicator. Names are never logged. */
    public static void reconnectIndicator(ReconnectInfo info, int valid) {
        try {
            if (!enabled() || info == null) return;
            int devices = info.deviceNameList == null ? 0 : info.deviceNameList.length;
            StringBuffer services = new StringBuffer();
            if (info.serviceTypeList != null) {
                for (int i = 0; i < info.serviceTypeList.length && i < 8; i++) {
                    services.append(i == 0 ? "" : ",").append("0x").append(Integer.toHexString(info.serviceTypeList[i]));
                }
            }
            log(System.currentTimeMillis(), "reconnect indicator=" + info.reconnectIndicator + " valid=" + valid
                    + " devices=" + devices + " services=[" + services + "]" + INSTANCE.sessionNote());
        } catch (Throwable ignored) {
            // Evidence is optional.
        }
    }

    private synchronized String sessionNote() {
        return sessionPhone == null ? "" : " (wireless session live)";
    }

    /** Pcm4acWirelessFix: the phone ("AABBCCDDEEFF") whose wireless CarPlay session SI reports live. */
    public static void session(String key, boolean live) {
        try {
            synchronized (INSTANCE) {
                String now = live ? key : null;
                if (now == null ? INSTANCE.sessionPhone == null : now.equals(INSTANCE.sessionPhone)) return;
                INSTANCE.sessionPhone = now;
            }
            if (enabled()) log(System.currentTimeMillis(), live ? "wireless session live" : "wireless session ended");
        } catch (Throwable ignored) {
            // Evidence is optional.
        }
    }

    /** r6: log each phone's active-profile mask when it changes ("phone #n", never the
     * address) and return the addresses that left the bonded list. */
    String[] track(TrustedDevice[] devices, long now, StringBuffer notes) {
        Map current = new HashMap();
        for (int i = 0; i < devices.length; i++) {
            TrustedDevice device = devices[i];
            if (device == null) continue;
            String address = address(device.deviceAddress);
            if (address == null) continue;
            Integer before = (Integer) current.get(address);
            current.put(address, new Integer(device.activeServiceTypes | (before == null ? 0 : before.intValue())));
        }
        for (Iterator i = current.entrySet().iterator(); i.hasNext();) {
            Map.Entry entry = (Map.Entry) i.next();
            Object address = entry.getKey();
            Integer number = (Integer) numbers.get(address);
            if (number == null && numbers.size() < 32) {
                number = new Integer(numbers.size() + 1);
                numbers.put(address, number);
            }
            Integer old = (Integer) masks.get(address);
            Integer mask = (Integer) entry.getValue();
            if (number != null && (old == null || old.intValue() != mask.intValue())) {
                String key = strip((String) address);
                notes.append("phone #").append(number).append(" profiles 0x")
                    .append(old == null ? "-" : Integer.toHexString(old.intValue())).append(" -> 0x")
                    .append(Integer.toHexString(mask.intValue()))
                    .append(key.equals(sessionPhone) ? " (wireless session live)" : "").append('\n');
            }
        }
        masks.clear();
        masks.putAll(current);
        String[] removed = new String[0];
        if (bonded == null) {
            bonded = current;
        } else if (settled(now)) {
            java.util.Vector gone = new java.util.Vector();
            for (Iterator i = bonded.keySet().iterator(); i.hasNext();) {
                Object address = i.next();
                if (!current.containsKey(address)) gone.addElement(address);
            }
            removed = new String[gone.size()];
            gone.copyInto(removed);
            bonded = current;
        } else {
            // Bluetooth off or just switched on: the list may be empty or partial.
            // Nothing leaves the baseline until it is trustworthy again.
            bonded.putAll(current);
        }
        return removed;
    }

    /** Entry of terminalmode BTDSIController.updateUserFriendlyName. */
    public static void userFriendlyName(String name, int valid) {
        try {
            if (!enabled()) return;
            Pcm4acVehicleData.bluetoothName(name, valid);
        } catch (Throwable ignored) {
            // Without the vehicle-data add-on the stock name stays.
        }
    }

    public static synchronized void trustedDevices(TrustedDevice[] devices, int valid) {
        try {
            if (!INSTANCE.called) {
                INSTANCE.called = true;
                if (enabled()) {
                    log(System.currentTimeMillis(), "first trusted-device callback valid=" + valid
                            + " devices=" + (devices == null ? -1 : devices.length));
                }
            }
        } catch (Throwable ignored) {
            // Keep the stock DSI notification independent of the optional trial.
        }
        if (valid != 1 || devices == null) return;
        try {
            long now = System.currentTimeMillis();
            StringBuffer notes = new StringBuffer();
            String[] removed = INSTANCE.track(devices, now, notes);
            if (enabled()) {
                String text = notes.toString();
                for (int a = 0, b; a < text.length(); a = b + 1) {
                    b = text.indexOf('\n', a);
                    log(now, text.substring(a, b));
                }
                // A phone deleted in the PCM must also leave the wireless policy
                // (known=/last_used=): only the Audi settings service did that.
                if (removed.length > 0 && ACTIVE.isFile() && !RESETTING.exists()) {
                    StringBuffer lines = new StringBuffer();
                    for (int i = 0; i < removed.length; i++) {
                        lines.append(removed[i]).append(' ').append(now).append(' ')
                            .append(++INSTANCE.forgetSequence).append('\n');
                    }
                    try {
                        write(FORGET, lines.toString(), false);
                        log(now, "phone deleted from the PCM list; forget handed to the daemon (" + removed.length + ")");
                    } catch (IOException error) {
                        log(now, "could not write the forget request");
                    }
                }
            }
            Event event = INSTANCE.observe(devices, now);
            // 0.6.17: every new bond is tagged "pair" (Pcm4acPairWindow.bond).
            // 0.6.16: a bond inside the pairing window (which it ends), or while the
            // PCM is visible from its own Bluetooth menu, tags the probe "pair": only
            // such a probe lets the daemon dial a phone that is not yet a known CarPlay phone.
            // 0.6.16 r2: a phone already bonded (calls only, never CarPlay) that reconnects
            // while the window is open is tagged too; the window stays open until a session.
            // The daemon still never dials a denied= phone.
            boolean pair = event != null && event.address != null
                && ("new bond".equals(event.reason) ? Pcm4acPairWindow.bonded(now)
                    : "reconnect".equals(event.reason) && Pcm4acPairWindow.windowOpen());
            if (event == null || !enabled()) return;
            if (event.address == null || !ACTIVE.isFile() || RESETTING.exists()) {
                log(now, event.reason + " (no probe)");
                return;
            }
            log(now, "observed " + event.reason + (pair ? ("new bond".equals(event.reason)
                ? " (first pairing)" : " while the pairing window is open") : ""));
            try {
                write(PROBE, event.address + " " + now + " " + (++INSTANCE.sequence) + (pair ? " pair" : "") + "\n", false);
                log(now, "queued " + event.reason + (pair ? " pair" : "") + " probe");
            } catch (IOException error) {
                log(now, "could not write " + event.reason + " probe");
            }
        } catch (Throwable ignored) {
            // Keep the stock DSI notification independent of the optional trial.
        }
    }

    /**
     * 0.6.16 r2, Pcm4acPairWindow: the window has just opened (or was extended). A phone
     * already connected over Bluetooth raises no trusted-device change, so it gets
     * one "pair" probe now: the daemon dials it unless it is a denied= phone.
     * With several phones connected none is chosen; reconnecting one tags it.
     */
    static void pairConnected(long now) {
        try {
            if (!enabled()) return;
            if (!ACTIVE.isFile() || RESETTING.exists()) {
                log(now, "pair window: wireless not active (no probe)");
                return;
            }
            Map current = INSTANCE.peers; // replaced, never changed in place
            String active = null;
            int count = 0;
            if (current != null) {
                for (Iterator i = current.entrySet().iterator(); i.hasNext();) {
                    Map.Entry entry = (Map.Entry) i.next();
                    if (Boolean.TRUE.equals(entry.getValue())) {
                        active = (String) entry.getKey();
                        count++;
                    }
                }
            }
            if (count != 1) {
                log(now, count == 0 ? "pair window: no phone connected over Bluetooth yet"
                    : "pair window: several phones connected; reconnect the one to use");
                return;
            }
            int seq;
            synchronized (INSTANCE) {
                INSTANCE.cooldown.put(active, new Long(now));
                seq = ++INSTANCE.sequence;
            }
            write(PROBE, active + " " + now + " " + seq + " pair\n", false);
            log(now, "queued connected-phone pair probe");
        } catch (Throwable ignored) {
            // The window still lets a new phone pair.
        }
    }

    Event observe(TrustedDevice[] devices, long now) {
        Map current = new HashMap();
        for (int i = 0; i < devices.length; i++) {
            TrustedDevice device = devices[i];
            if (device == null) continue;
            String address = address(device.deviceAddress);
            if (address != null) {
                boolean active = device.activeServiceTypes != 0 || Boolean.TRUE.equals(current.get(address));
                current.put(address, Boolean.valueOf(active));
            }
        }
        if (peers == null) {
            peers = current;
            // 0.6.12: a phone already connected when the HMI starts (US 0.6.11:
            // profiles 0x10022 at the baseline) was never dialled by the car;
            // the daemon dials it now (new-peer probe: never a refused phone).
            String active = null;
            int count = 0;
            for (Iterator i = current.entrySet().iterator(); i.hasNext();) {
                Map.Entry entry = (Map.Entry) i.next();
                if (Boolean.TRUE.equals(entry.getValue())) {
                    active = (String) entry.getKey();
                    count++;
                }
            }
            if (count == 1) {
                return new Event(active, "connected at startup");
            }
            return new Event(null, count > 1 ? "trusted-device baseline, several phones connected"
                : "trusted-device baseline");
        }
        for (Iterator i = cooldown.values().iterator(); i.hasNext();) {
            long previous = ((Long) i.next()).longValue();
            if (now < previous || now - previous >= COOLDOWN_MS) i.remove();
        }
        Event candidate = null;
        int count = 0;
        for (Iterator i = current.entrySet().iterator(); i.hasNext();) {
            Map.Entry entry = (Map.Entry) i.next();
            String address = (String) entry.getKey();
            Boolean previous = (Boolean) peers.get(address);
            if (!cooldown.containsKey(address)
                    && (previous == null || (!previous.booleanValue() && Boolean.TRUE.equals(entry.getValue())))) {
                candidate = new Event(address, previous == null ? "new bond" : "reconnect");
                count++;
            }
        }
        peers = current;
        if (count > 1) return new Event(null, "multiple eligible Bluetooth devices");
        if (candidate != null) cooldown.put(candidate.address, new Long(now));
        return candidate;
    }

    private static String address(String value) {
        if (value == null || value.length() != 17) return null;
        StringBuffer normalized = new StringBuffer(17);
        for (int i = 0; i < 17; i++) {
            char ch = Character.toUpperCase(value.charAt(i));
            if (i % 3 == 2) {
                if (ch != ':' && ch != '-') return null;
                normalized.append(':');
            } else {
                if ("0123456789ABCDEF".indexOf(ch) < 0) return null;
                normalized.append(ch);
            }
        }
        String result = normalized.toString();
        return "00:00:00:00:00:00".equals(result) || "FF:FF:FF:FF:FF:FF".equals(result) ? null : result;
    }

    private static void write(File file, String text, boolean append) throws IOException {
        FileOutputStream out = new FileOutputStream(file, append);
        try {
            out.write(text.getBytes("US-ASCII"));
        } finally {
            out.close();
        }
    }

    private static void log(long time, String text) {
        try {
            write(LOG, time + " " + text + "\n", LOG.length() < 32768);
        } catch (Throwable ignored) {
            // Evidence is optional.
        }
    }
}
