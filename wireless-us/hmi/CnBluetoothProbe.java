package local.pcm4;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.util.HashMap;
import java.util.Iterator;
import java.util.Map;
import org.dsi.ifc.bluetooth.TrustedDevice;

/** Observes the stock DSI trusted-device notification on CN MU0815. */
public final class CnBluetoothProbe {
    private static final long COOLDOWN_MS = 20000L;
    private static final File ENABLED = new File("/mnt/app/root/pcm4-wireless/cn-hmi-callback");
    private static final File ACTIVE = new File("/ramdisk/var/run/pcm4-wireless/active");
    private static final File RESETTING = new File("/mnt/persist/pcm4-wireless/resetting");
    private static final File PROBE = new File("/tmp/carplay_bt_probe");
    private static final File LOG = new File("/tmp/pcm4-bt-callback.log");
    private static final CnBluetoothProbe INSTANCE = new CnBluetoothProbe();

    private Map peers;
    private final Map cooldown = new HashMap();
    private int sequence;
    private boolean called;

    static {
        // Distinguish "patched listener never loaded" from "never invoked".
        try {
            if (ENABLED.isFile()) log(System.currentTimeMillis(), "callback class loaded");
        } catch (RuntimeException ignored) {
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

    public static synchronized void trustedDevices(TrustedDevice[] devices, int valid) {
        try {
            if (!INSTANCE.called) {
                INSTANCE.called = true;
                if (ENABLED.isFile()) {
                    log(System.currentTimeMillis(), "first trusted-device callback valid=" + valid
                            + " devices=" + (devices == null ? -1 : devices.length));
                }
            }
        } catch (RuntimeException ignored) {
            // Keep the stock DSI notification independent of the optional trial.
        }
        if (valid != 1 || devices == null) return;
        try {
            long now = System.currentTimeMillis();
            Event event = INSTANCE.observe(devices, now);
            if (event == null || !ENABLED.isFile()) return;
            if (event.address == null || !ACTIVE.isFile() || RESETTING.exists()) {
                log(now, event.reason + " (no probe)");
                return;
            }
            log(now, "observed " + event.reason);
            try {
                write(PROBE, event.address + " " + now + " " + (++INSTANCE.sequence) + "\n", false);
                log(now, "queued " + event.reason + " probe");
            } catch (IOException error) {
                log(now, "could not write " + event.reason + " probe");
            }
        } catch (RuntimeException ignored) {
            // Keep the stock DSI notification independent of the optional trial.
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
            return new Event(null, "trusted-device baseline");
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
            write(LOG, time + " " + text + "\n", LOG.length() < 8192);
        } catch (IOException ignored) {
            // Evidence is optional.
        }
    }
}
