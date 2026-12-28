/*
 * PCM4 app framework core. GPL-3.0-only.
 */
package local.pcm4;

import java.util.Hashtable;

import org.dsi.ifc.base.DSIBase;
import org.dsi.ifc.base.DSIListener;
import org.dsi.ifc.carcomfort.DoorLockingLockStatus;
import org.osgi.framework.BundleContext;
import org.osgi.framework.ServiceReference;
import org.osgi.framework.ServiceRegistration;

/**
 * Vehicle values for apps (local.pcm4.api.Vehicle signal order), read-only.
 * From the car app prototype (mib/prototype Pcm4acCarAppData):
 *   SPEED .. SELECTOR: the snapshot files the shipped vehicle helper
 *   (Pcm4acVehicleData) writes from DSI values the HMI already receives:
 *   /tmp/pcm4-vdata.bin (PVD2) and /tmp/pcm4-vehicle.bin (PVD1, P/R/N/D);
 *   a file older than FRESH_MS is not used.
 *   doors, hood, tailgate: DSICarComfort attribute 7 (DoorLockingLockStatus);
 *   low beam: DSIGeneralVehicleStates attribute 5. Both listeners are bound
 *   only while an app that needs=vehicle is shown, and only notify: nothing
 *   is ever sent to the car.
 * Test hook: /tmp/pcm4ac-apps-demo (key=value lines, the prototype's
 * /tmp/pcm4ac-carapp-demo keys) replaces every source.
 */
final class Pcm4acAppsVehicle {
    static String vdataPath = "/tmp/pcm4-vdata.bin", vehiclePath = "/tmp/pcm4-vehicle.bin",
                  demoPath = "/tmp/pcm4ac-apps-demo";
    static final long FRESH_MS = 3000L;
    static final int COUNT = local.pcm4.api.Vehicle.COUNT;
    static final String COMFORT = "org.dsi.ifc.carcomfort.DSICarComfort",
        COMFORT_LISTENER = "org.dsi.ifc.carcomfort.DSICarComfortListener",
        GENERAL = "org.dsi.ifc.generalvehiclestates.DSIGeneralVehicleStates",
        GENERAL_LISTENER = "org.dsi.ifc.generalvehiclestates.DSIGeneralVehicleStatesListener";
    static final int ATTR_LOCK_STATUS = 7, ATTR_DIMMED_HEADLIGHT = 5, ATTR_VALID = 1;
    /* api.Vehicle ids of the door parts, in DoorLockingLockStatus order. */
    static final int[] PARTS = { local.pcm4.api.Vehicle.DOOR_DRIVER, local.pcm4.api.Vehicle.DOOR_PASSENGER,
        local.pcm4.api.Vehicle.DOOR_REAR_LEFT, local.pcm4.api.Vehicle.DOOR_REAR_RIGHT,
        local.pcm4.api.Vehicle.HOOD, local.pcm4.api.Vehicle.TAILGATE };

    /** One reading: value and validity per api.Vehicle signal. */
    static final class Snapshot {
        final float[] v = new float[COUNT];
        final boolean[] ok = new boolean[COUNT];
        boolean demo;

        void set(int signal, float value) { v[signal] = value; ok[signal] = true; }

        boolean same(Snapshot o) {
            if (o == null || o.demo != demo) return false;
            for (int i = 0; i < COUNT; i++) {
                if (ok[i] != o.ok[i]) return false;
                if (ok[i] && Float.floatToIntBits(v[i]) != Float.floatToIntBits(o.v[i])) return false;
            }
            return true;
        }

        /** Bit per valid signal, for the log. */
        int mask() {
            int m = 0;
            for (int i = 0; i < COUNT; i++) if (ok[i]) m |= 1 << i;
            return m;
        }
    }

    /* ---------------- listener state ---------------- */

    private final int[] doors = new int[PARTS.length];
    private int lowBeam = -1;

    Pcm4acAppsVehicle() {
        for (int i = 0; i < doors.length; i++) doors[i] = -1;
    }

    synchronized void lockStatus(int[] parts, boolean valid) {
        for (int i = 0; i < doors.length; i++)
            doors[i] = valid && parts != null && (parts[i] == 0 || parts[i] == 1) ? parts[i] : -1;
    }

    synchronized void dimmedHeadlight(boolean on, boolean valid) {
        lowBeam = valid ? (on ? 1 : 0) : -1;
    }

    final class Comfort extends Pcm4acAppsComfortAdapter {
        public void updateDoorLockingLockStatus(DoorLockingLockStatus s, int valid) {
            try {
                if (valid != ATTR_VALID || s == null) { lockStatus(null, false); return; }
                lockStatus(new int[] { s.driverDoor, s.codriverDoor, s.fondDoorLeft, s.fondDoorRight, s.hood, s.bootlid }, true);
            } catch (Throwable ignored) {
                // A listener never throws into the DSI dispatcher.
            }
        }
    }

    final class General extends Pcm4acGeneralAdapter {
        public void updateDimmedHeadlight(boolean on, int valid) {
            try {
                dimmedHeadlight(on, valid == ATTR_VALID);
            } catch (Throwable ignored) {
                // As above.
            }
        }
    }

    /* ---------------- DSI binding (notifications only) ---------------- */

    private static final class Binding {
        ServiceReference reference;
        DSIBase dsi;
        ServiceRegistration registration;
        DSIListener listener;
        int[] attrs;
    }

    private BundleContext context;
    private Binding comfort, general;

    /** Registers the two listeners; a failure leaves those values invalid. A note for the log (names only). */
    synchronized String bind(Object bundleContext) {
        if (!(bundleContext instanceof BundleContext)) return "bind: no bundle context";
        context = (BundleContext)bundleContext;
        StringBuffer note = new StringBuffer("bind:");
        if (comfort == null) {
            try {
                comfort = bindOne(COMFORT, COMFORT_LISTENER, new Comfort(), new int[] { ATTR_LOCK_STATUS });
                note.append(comfort == null ? " comfort=absent" : " comfort=ok");
            } catch (Throwable t) {
                note.append(" comfort=").append(t.getClass().getName());
            }
        }
        if (general == null) {
            try {
                general = bindOne(GENERAL, GENERAL_LISTENER, new General(), new int[] { ATTR_DIMMED_HEADLIGHT });
                note.append(general == null ? " general=absent" : " general=ok");
            } catch (Throwable t) {
                note.append(" general=").append(t.getClass().getName());
            }
        }
        return note.toString();
    }

    /** As the stock ServiceManagerImpl.registerDSIListener + DSIBase.setNotification. */
    private Binding bindOne(String service, String listenerName, DSIListener listener, int[] attrs) throws Exception {
        ServiceReference[] refs = context.getServiceReferences(service, null);
        if (refs == null) return null;
        for (int i = 0; i < refs.length; i++) {
            Object dsi = context.getService(refs[i]);
            if (!(dsi instanceof DSIBase)) {
                if (dsi != null) context.ungetService(refs[i]);
                continue;
            }
            Binding b = new Binding();
            b.reference = refs[i];
            b.dsi = (DSIBase)dsi;
            b.listener = listener;
            b.attrs = attrs;
            try {
                Hashtable properties = new Hashtable(2);
                properties.put("DEVICE_NAME", listenerName);
                properties.put("DEVICE_INSTANCE", new Integer(0));
                b.registration = context.registerService("org.dsi.ifc.base.DSIListener", listener, properties);
                b.dsi.setNotification(attrs, listener);
            } catch (Exception failed) {
                release(b);
                throw failed;
            }
            return b;
        }
        return null;
    }

    private void release(Binding b) {
        if (b == null) return;
        try { if (b.dsi != null) b.dsi.clearNotification(b.attrs, b.listener); } catch (Throwable ignored) { }
        try { if (b.registration != null) b.registration.unregister(); } catch (Throwable ignored) { }
        try { if (b.reference != null && context != null) context.ungetService(b.reference); } catch (Throwable ignored) { }
    }

    /** Removes the listeners; door and light values become invalid. */
    synchronized void unbind() {
        release(comfort);
        release(general);
        comfort = general = null;
        for (int i = 0; i < doors.length; i++) doors[i] = -1;
        lowBeam = -1;
    }

    /* ---------------- snapshot ---------------- */

    Snapshot read(long now) {
        Snapshot s = new Snapshot();
        String text = Pcm4acAppsStore.readText(demoPath, 512);
        if (text != null) {
            s.demo = true;
            demo(text, s);
            return s;
        }
        byte[] b = Pcm4acAppsStore.readBytes(vdataPath, 24 + 4 * 64);
        if (b != null && b.length >= 24 && b[0] == 'P' && b[1] == 'V' && b[2] == 'D' && b[3] == '2' && b[4] == 1) {
            int count = b[5] & 0xFF;
            if (b.length >= 24 + 4 * count && fresh(now, le32(b, 12))) {
                long valid = (le32(b, 16) & 0xFFFFFFFFL) | ((long)le32(b, 20) << 32);
                if (count < 64) valid &= (1L << count) - 1L;
                pvd2(s, b, count, valid, local.pcm4.api.Vehicle.SPEED, Pcm4acVehicleData.S_SPEED, 0f, 500f);
                pvd2(s, b, count, valid, local.pcm4.api.Vehicle.GEAR, Pcm4acVehicleData.S_GEAR, 0f, 99f);
                pvd2(s, b, count, valid, local.pcm4.api.Vehicle.GEAR_RECOMMENDED, Pcm4acVehicleData.S_GEAR_RECOMMENDED, 0f, 99f);
                pvd2(s, b, count, valid, local.pcm4.api.Vehicle.CRUISE_ACTIVE, Pcm4acVehicleData.S_ACC_ACTIVE, 0f, 1f);
                pvd2(s, b, count, valid, local.pcm4.api.Vehicle.RANGE, Pcm4acVehicleData.S_RANGE, 0f, 5000f);
                pvd2(s, b, count, valid, local.pcm4.api.Vehicle.OUTSIDE_TEMP, Pcm4acVehicleData.S_OUTSIDE_TEMP, -60f, 80f);
                pvd2(s, b, count, valid, local.pcm4.api.Vehicle.STANDSTILL, Pcm4acVehicleData.S_STANDSTILL, 0f, 1f);
                pvd2(s, b, count, valid, local.pcm4.api.Vehicle.REVERSE, Pcm4acVehicleData.S_REVERSE, 0f, 1f);
            }
        }
        b = Pcm4acAppsStore.readBytes(vehiclePath, 32);
        if (b != null && b.length >= 18 && b[0] == 'P' && b[1] == 'V' && b[2] == 'D' && b[3] == '1' && b[4] == 1
            && fresh(now, le32(b, 14)) && (b[5] & Pcm4acVehicleData.VALID_GEAR) != 0 && b[8] >= 1 && b[8] <= 4)
            s.set(local.pcm4.api.Vehicle.SELECTOR, b[8]);
        synchronized (this) {
            for (int i = 0; i < doors.length; i++) if (doors[i] >= 0) s.set(PARTS[i], doors[i]);
            if (lowBeam >= 0) s.set(local.pcm4.api.Vehicle.LOW_BEAM, lowBeam);
        }
        return s;
    }

    private static void pvd2(Snapshot s, byte[] b, int count, long valid, int signal, int index, float low, float high) {
        if (index >= count || (valid & (1L << index)) == 0) return;
        float f = Float.intBitsToFloat(le32(b, 24 + 4 * index));
        if (Float.isNaN(f) || Float.isInfinite(f) || f < low || f > high) return;
        s.set(signal, f);
    }

    static final String[] DEMO_KEYS = { "speed", "gear", "shift", "cruise", "range", "temp", "standstill", "reverse",
        "mode", "driver", "passenger", "rearleft", "rearright", "hood", "boot", "lights" };

    static void demo(String text, Snapshot s) {
        int at = 0;
        while (at < text.length()) {
            int end = text.indexOf('\n', at);
            if (end < 0) end = text.length();
            String line = text.substring(at, end).trim();
            at = end + 1;
            int eq = line.indexOf('=');
            if (eq <= 0) continue;
            String k = line.substring(0, eq).trim(), x = line.substring(eq + 1).trim();
            float f;
            try { f = Float.parseFloat(x); } catch (NumberFormatException bad) { continue; }
            for (int i = 0; i < DEMO_KEYS.length; i++) if (DEMO_KEYS[i].equals(k)) s.set(i, f);
        }
    }

    static boolean fresh(long now, int stampMs) {
        int age = (int)now - stampMs;
        return age >= -1000 && age <= FRESH_MS;
    }

    static int le32(byte[] b, int at) {
        return (b[at] & 0xFF) | (b[at + 1] & 0xFF) << 8 | (b[at + 2] & 0xFF) << 16 | (b[at + 3] & 0xFF) << 24;
    }
}
