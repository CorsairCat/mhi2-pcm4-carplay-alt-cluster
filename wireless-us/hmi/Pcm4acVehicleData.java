package local.pcm4;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.RandomAccessFile;

import de.audi.app.terminalmode.osgi.IServiceManager;
import de.audi.atip.sysapp.carcoding.Coding;
import de.audi.atip.sysapp.carcoding.ISysConstManager;
import org.osgi.framework.ServiceReference;
import org.dsi.ifc.bluetooth.DSIBluetooth;
import org.dsi.ifc.bluetooth.DSIBluetoothListener;
import org.dsi.ifc.audio.AmplifierCapabilities;
import org.dsi.ifc.audio.DSISound;
import org.dsi.ifc.audio.DSISoundListener;
import org.dsi.ifc.base.DSIBase;
import org.dsi.ifc.base.DSIListener;
import org.dsi.ifc.carkombi.DSICarKombi;
import org.dsi.ifc.carkombi.DSICarKombiListener;
import org.dsi.ifc.carvehiclestates.DSICarVehicleStates;
import org.dsi.ifc.carvehiclestates.DSICarVehicleStatesListener;
import org.dsi.ifc.carkombi.BCMaxValues;
import org.dsi.ifc.carkombi.BCTankLevel;
import org.dsi.ifc.carvehiclestates.DynamicVehicleInfoHighFrequent;
import org.dsi.ifc.carvehiclestates.DynamicVehicleInfoHighFrequentViewOptions;
import org.dsi.ifc.carvehiclestates.DynamicVehicleInfoMidFrequent;
import org.dsi.ifc.carvehiclestates.DynamicVehicleInfoMidFrequentViewOptions;
import org.dsi.ifc.carvehiclestates.SemiStaticDataViewOptions;
import org.dsi.ifc.carvehiclestates.SemiStaticVehicleData;
import org.dsi.ifc.generalvehiclestates.DSIGeneralVehicleStates;
import org.dsi.ifc.generalvehiclestates.DSIGeneralVehicleStatesListener;
import org.dsi.ifc.generalvehiclestates.TankInfo;
import org.dsi.ifc.global.CarBCAcceleration;
import org.dsi.ifc.global.CarBCCurrentRange;
import org.dsi.ifc.global.CarBCDistance;
import org.dsi.ifc.global.CarBCSpeed;
import org.dsi.ifc.global.CarBCTemperature;
import org.dsi.ifc.global.CarViewOption;
import org.osgi.framework.ServiceReference;

/**
 * Vehicle snapshot for both iAP2 links (A18).
 *
 * The terminalmode ServiceManagerImpl constructor hands its service manager
 * here. This class subscribes, next to stock, to the DSI values the HMI
 * already receives and writes five times a second
 *
 *   /tmp/pcm4-vehicle.bin = "PVD1" + CMD_VEHICLE payload (14 bytes, LE)
 *   [ver=1][valid][u16 speed cm/s][u8 gear][u16 range km][i16 temp 0.1 C]
 *   [u8 fuel warning][u32 ms]
 *
 * which the wireless hook (hook/vehicle, CP_VEHICLE_FILE) and the wired
 * helper (pcm4-iap2-vehicle, stock libiap2client) both read. The sources are
 * the ones the Audi VehicleDataModule uses:
 *   speed       DSICarVehicleStates DynamicVehicleInfoHighFrequent (14)
 *   gear        DSIGeneralVehicleStates reverse (20), standstill (22), mode (32)
 *   fuel warn   DSIGeneralVehicleStates TankInfo (4)
 *   range       DSICarKombi total range (69), else range 1 (8)
 *   outside     DSICarKombi outside temperature (65)
 * A value is marked valid only while DSI says so; speed only while fresher
 * than 1 s. Nothing here may throw into the stock constructor.
 *
 * A19 adds the full catalog, ten times a second (docs/VEHICLE_DATA_PROTOCOL.md):
 *
 *   /tmp/pcm4-vdata.bin = "PVD2" [u8 ver=1][u8 count][u16 flags=0][u32 seq]
 *                         [u32 ms][u64 valid bits] count x f32   (LE)
 *
 * Signal i is valid while its bit is set; the index table is SIGNALS below and
 * wireless-us/vdata/pcm4_vdata.c (same order). Values are DSI's, converted to
 * metric where DSI names a unit; the rest are raw. No VIN, key or position.
 * The probe part logs, once a minute, which DSI attributes update and how
 * often, the DSI view options, and the motion sign/unit check (motionSample).
 *
 * A21: the motion check also calibrates (Pcm4acVehicleMotion): 200 ms window means
 * of acceleration and yaw rate go to /tmp/pcm4-motion.bin once a second, in
 * m/s^2 and deg/s, only after the units and signs are known and only while the
 * motion switch (/tmp/pcm4-flags-state motion=, default on) is on. The
 * calibration is read from the keeper's boot copy /tmp/pcm4-motion-calibration
 * (else /mnt/persist/pcm4-wireless/motion-calibration); a new one is written
 * there for the root keeper to persist.
 */
public final class Pcm4acVehicleData implements Runnable {
    static final File OUT = new File("/tmp/pcm4-vehicle.bin");
    static final File TMP = new File("/tmp/pcm4-vehicle.bin.new");
    static final File DISABLED = new File("/mnt/app/root/pcm4-wireless/vehicle-data.disabled");
    private static final File LOG = new File("/tmp/pcm4-vehicle-hmi.log");
    /** The PCM's Bluetooth name, used as the car's CarPlay name on both links (UTF-8, one line). */
    static final File NAME_OUT = new File("/tmp/pcm4-bt-name");
    static final File NAME_TMP = new File("/tmp/pcm4-bt-name.new");
    static final int NAME_MAX_CHARS = 32;
    /** r7: the car model from the PCM coding ("Cayenne"), for the "<model> <id>" CarPlay name. */
    static final File MODEL_OUT = new File("/tmp/pcm4-car-model");
    static final File MODEL_TMP = new File("/tmp/pcm4-car-model.new");
    /** 0.8.6: the car's amplifier type from DSISound (the stock tone app's
     *  AmplifierVariant values: 19 Premium BOSE Porsche, 23 Advanced Burmester
     *  Porsche), one number. The receiver hook offers 5.1 buffered music only
     *  for those two; the settings page labels the switch from it. */
    static final File AMP_OUT = new File("/tmp/pcm4-amplifier");
    static final File AMP_TMP = new File("/tmp/pcm4-amplifier.new");

    static final int VALID_SPEED = 0x01, VALID_GEAR = 0x02, VALID_RANGE = 0x04,
                     VALID_TEMP = 0x08, VALID_WARNING = 0x10;
    static final int GEAR_DRIVE = 1, GEAR_REVERSE = 2, GEAR_NEUTRAL = 3, GEAR_PARK = 4;

    private static final int ATTR_VALID = 1, BC_VALID = 1, UNIT_IMPERIAL = 1;
    /* Range 1 (8), total distance (10), tank 1 (23), coolant (63), oil temperature value (64),
     * outside (65), total range (69), max values (76). */
    private static final int[] KOMBI_ATTRS = { 8, 10, 23, 63, 64, 65, 69, 76 };
    /* Tank info (4), reverse (20), standstill (22), parking brake (28), transmission mode (32). */
    private static final int[] GENERAL_ATTRS = { 4, 20, 22, 28, 32 };
    /* View options (12, 13, 16), high (14) and mid (15) frequency info, semi-static (17).
     * Never 3/4 (VIN) or 5/6 (key). */
    private static final int[] DYNAMIC_ATTRS = { 12, 13, 14, 15, 16, 17 };
    private static final int[] BLUETOOTH_ATTRS = { 9 }; // ATTR_USERFRIENDLYNAME
    private static final int[] SOUND_ATTRS = { 35 }; // ATTR_ACTIVEAMPLIFIERCAPABILITIES
    private static final long PERIOD_MS = 100L, SPEED_FRESH_MS = 1000L;

    /* ---------------- A21 motion ---------------- */

    static final File MOTION_OUT = new File("/tmp/pcm4-motion.bin");
    static final File MOTION_TMP = new File("/tmp/pcm4-motion.bin.new");
    static final File CAL_PERSIST = new File("/mnt/persist/pcm4-wireless/motion-calibration");
    static final File CAL_SAVED = new File("/tmp/pcm4-motion-calibration.saved");
    static final File CAL_OUT = new File("/tmp/pcm4-motion-calibration");
    static final File CAL_TMP = new File("/tmp/pcm4-motion-calibration.new");
    static final File MOTION_STATE = new File("/tmp/pcm4-motion-state");
    static final File MOTION_STATE_TMP = new File("/tmp/pcm4-motion-state.new");
    final Pcm4acVehicleMotion motion = new Pcm4acVehicleMotion();
    static final File FLAGS_STATE = new File("/tmp/pcm4-flags-state");
    private boolean calLoaded, calFromDrive, motionOn = true;
    private String calLogged = "";

    /* ---------------- PVD2 catalog ---------------- */

    static final File OUT2 = new File("/tmp/pcm4-vdata.bin");
    static final File TMP2 = new File("/tmp/pcm4-vdata.bin.new");

    static final int S_SPEED = 0, S_ACC_LONG = 1, S_ACC_LAT = 2, S_YAW = 3, S_RPM = 4, S_TORQUE = 5,
        S_POWER = 6, S_BOOST_ABS = 7, S_BOOST_REL = 8, S_BRAKE_PRESSURE = 9, S_ACCEL_PEDAL = 10,
        S_STEERING = 11, S_WHEEL_FL = 12, S_WHEEL_FR = 13, S_WHEEL_RL = 14, S_WHEEL_RR = 15,
        S_TORQUE_FL = 16, S_TORQUE_FR = 17, S_TORQUE_RL = 18, S_TORQUE_RR = 19, S_AWD_TORQUE = 20,
        S_OVERSTEER = 21, S_UNDERSTEER = 22, S_POWERMETER = 23, S_SHIFT_LIGHT = 24, S_GEAR = 25,
        S_GEAR_RECOMMENDED = 26, S_GEARBOX_TEMP = 27, S_BATTERY_V = 28, S_TYRE_FL = 29, S_TYRE_FR = 30,
        S_TYRE_RL = 31, S_TYRE_RR = 32, S_OIL_TEMP = 33, S_COOLANT_TEMP = 34, S_FUEL_LEVEL = 35,
        S_RANGE = 36, S_OUTSIDE_TEMP = 37, S_ODOMETER = 38, S_MAX_LAT_LEFT = 39, S_MAX_LAT_RIGHT = 40,
        S_MAX_LONG_POS = 41, S_MAX_LONG_NEG = 42, S_MAX_SPEED = 43, S_REVERSE = 44, S_PARKING_BRAKE = 45,
        S_BRAKING = 46, S_CLUTCH = 47, S_ACC_ACTIVE = 48, S_STANDSTILL = 49, S_FUEL_WARNING = 50,
        SIGNAL_COUNT = 51;
    /* Signals that come from DSI's high-frequency record go stale after 1 s without an update. */
    private static final long HF_SIGNALS = (1L << 25) - 1;   // 0..24
    private static final long FRESH_MS = 1000L;

    private final float[] values = new float[SIGNAL_COUNT];
    private final long[] stampedAt = new long[SIGNAL_COUNT];
    private long validBits;
    private int seq;

    /* Probe: updates per attribute in the current minute, and the motion check. */
    private int hfUpdates, mfUpdates, kombiUpdates, generalUpdates;
    /* Motion check (sign/unit of the DSI acceleration and yaw rate, logged only):
     *   long:  sum(a_long * dv/dt), sum((dv/dt)^2)            -> k_long = 1 when m/s^2, same sign
     *   lat:   sum(a_lat * v*yaw_rad), sum((v*yaw_rad)^2)     -> k_lat = 1 when m/s^2 and deg/s agree
     *   steer: sum(steering * yaw) sign
     * and the strongest turn of the minute (yaw, lateral, steering signs). */
    private double mLongXY, mLongXX, mLatXY, mLatXX, mSteerYaw;
    private int mLongN, mLatN;
    private float lastSpeedMs = -1f, turnYaw, turnLat, turnSteer;
    private long lastSpeedAt;
    private boolean loggedHfView, loggedMfView, loggedSemiView, loggedSemi, loggedMaxUnit;

    private static Pcm4acVehicleData instance;

    private final IServiceManager services;
    private final Object state = new Object();
    private int speedCms = -1;
    private long speedAt;
    private int reverse = -1, transGear = -1, fuelWarning = -1;
    private boolean standstill;
    private int rangeKmTotal = -1, rangeKm1 = -1;
    private int tempDc = Integer.MIN_VALUE;
    private boolean kombiBound, generalBound, dynamicBound, bluetoothBound, soundBound;

    private Pcm4acVehicleData(IServiceManager services) {
        this.services = services;
    }

    /** Host tests only: an instance that is never started. */
    static Pcm4acVehicleData forTest() {
        return new Pcm4acVehicleData(null);
    }

    /** Called at the end of every ServiceManagerImpl constructor; only the first one counts. */
    public static void start(IServiceManager services) {
        try {
            synchronized (Pcm4acVehicleData.class) {
                if (instance != null || services == null) return;
                if (DISABLED.exists()) {
                    log("vehicle data disabled by " + DISABLED);
                    return;
                }
                instance = new Pcm4acVehicleData(services);
            }
            Thread t = new Thread(instance, "pcm4-vehicle");
            t.setDaemon(true);
            t.start();
            log("vehicle data started");
        } catch (Throwable t) {
            log("vehicle data not started: " + t);
        }
    }

    public void run() {
        int ticks = 0, loggedValid = -1;
        long nextLog = 0L, nextProbe = 0L;
        // 0.6.13: no service-registry or DSI call from this thread while the stock
        // startup thread is still starting bundles (blank-HMI audit, item 1).
        // No fallback: without the flag this thread never binds (Fable review, 0.6.13).
        try {
            if (!Pcm4acSmiProbe.awaitStartup("vehicle data")) {
                log("vehicle data not started: HMI startup wait ended without the flag");
                return;
            }
            log("vehicle data starts after HMI startup");
        } catch (Throwable t) {
            log("vehicle data not started: " + t);
            return;
        }
        while (true) {
            try {
                Thread.sleep(PERIOD_MS);
            } catch (InterruptedException e) {
                return;
            }
            try {
                if (!allBound() && (ticks <= 600 ? ticks % 20 == 0 : ticks % 300 == 0)) bindMissing();
                ticks++;
                if (!kombiBound && !generalBound && !dynamicBound) continue;
                long now = System.currentTimeMillis();
                writeFile(encode2(now), TMP2, OUT2);
                if (ticks % 10 == 0) motionTick(now, ticks);
                if (ticks % 2 != 0) continue;           // PVD1 stays at 5 Hz
                byte[] p = snapshot(now);
                write(p);
                if (p[5] != loggedValid || now >= nextLog) {
                    loggedValid = p[5];
                    nextLog = now + 60000L;
                    log(describe(p));
                }
                if (now >= nextProbe) {
                    if (nextProbe != 0L) logProbe();
                    nextProbe = now + 60000L;
                }
            } catch (Throwable t) {
                log("vehicle data tick failed: " + t);
            }
        }
    }

    /* ---------------- PVD2 ---------------- */

    void put(int signal, float value, long now) {
        synchronized (state) {
            values[signal] = value;
            stampedAt[signal] = now;
            validBits |= 1L << signal;
        }
    }

    void putBool(int signal, boolean value, long now) {
        put(signal, value ? 1f : 0f, now);
    }

    void clear(int signal) {
        synchronized (state) { validBits &= ~(1L << signal); }
    }

    /** Valid bits after dropping stale high-frequency values. */
    long validAt(long now) {
        long v;
        synchronized (state) {
            v = validBits;
            for (int i = 0; i < SIGNAL_COUNT; i++) {
                if ((HF_SIGNALS & (1L << i)) != 0 && (now < stampedAt[i] || now - stampedAt[i] > FRESH_MS))
                    v &= ~(1L << i);
            }
        }
        return v;
    }

    byte[] encode2(long now) {
        long v = validAt(now);
        byte[] p = new byte[24 + 4 * SIGNAL_COUNT];
        p[0] = 'P'; p[1] = 'V'; p[2] = 'D'; p[3] = '2';
        p[4] = 1;
        p[5] = (byte)SIGNAL_COUNT;
        putInt(p, 8, ++seq);
        putInt(p, 12, (int)now);
        putInt(p, 16, (int)v);
        putInt(p, 20, (int)(v >>> 32));
        synchronized (state) {
            for (int i = 0; i < SIGNAL_COUNT; i++)
                putInt(p, 24 + 4 * i, (v & (1L << i)) != 0 ? Float.floatToIntBits(values[i]) : 0);
        }
        return p;
    }

    static void putInt(byte[] p, int off, int v) {
        p[off] = (byte)v; p[off + 1] = (byte)(v >> 8); p[off + 2] = (byte)(v >> 16); p[off + 3] = (byte)(v >> 24);
    }

    static float speedKmh(CarBCSpeed s) {
        return s.speedUnit == UNIT_IMPERIAL ? (float)(s.speedValue * 1.609344) : s.speedValue;
    }

    static float tempC(CarBCTemperature t) {
        return t.temperatureUnit == UNIT_IMPERIAL ? (float)((t.temperatureValue - 32.0) * 5.0 / 9.0) : t.temperatureValue;
    }

    static float distanceKm(CarBCDistance d) {
        return (float)(d.distanceUnit == UNIT_IMPERIAL ? d.distanceValue * 1.609344 : d.distanceValue);
    }

    void putAcceleration(int signal, CarBCAcceleration a, long now) {
        if (a != null && a.state == BC_VALID) put(signal, a.accelerationValue, now);
        else clear(signal);
    }

    /* ---------------- A21 motion ---------------- */

    /**
     * Once a second: the PVM1 file (only when calibrated and the motion switch
     * is on), the saved calibration (until loaded), and this drive's
     * calibration once a minute.
     */
    void motionTick(long now, int ticks) {
        if (!calLoaded && (ticks == 10 || ticks % 100 == 0) && ticks <= 6000) loadCalibration();
        if (ticks % 600 == 0) updateCalibration();
        byte[] p = motion.encode(now);                 // drains the windows either way
        boolean on = Pcm4acVehicleMotion.motionEnabled(readSmall(FLAGS_STATE));
        if (on != motionOn) {
            motionOn = on;
            log("motion output " + (on ? "on" : "off (switch)"));
        }
        if (p == null || !on) return;
        try {
            writeFile(p, MOTION_TMP, MOTION_OUT);
        } catch (IOException e) {
            log("motion file not written: " + e);
        }
    }

    static String readSmall(File f) {
        java.io.FileInputStream in = null;
        try {
            if (!f.isFile() || f.length() > 512) return null;
            in = new java.io.FileInputStream(f);
            byte[] b = new byte[512];
            int n = 0, r;
            while (n < b.length && (r = in.read(b, n, b.length - n)) > 0) n += r;
            return new String(b, 0, n, "US-ASCII");
        } catch (Throwable t) {
            return null;
        } finally {
            try { if (in != null) in.close(); } catch (IOException ignored) { }
        }
    }

    /** The keeper's boot copy in /tmp, else the persisted file (read-only here). */
    boolean loadCalibration() {
        if (calFromDrive) return calLoaded = true;
        File[] from = { CAL_OUT, CAL_SAVED, CAL_PERSIST };
        for (int i = 0; i < from.length; i++) {
            String text = readSmall(from[i]);
            if (text != null && motion.load(text, "saved")) {
                calLoaded = true;
                motionState();
                return true;
            }
        }
        return false;
    }

    /** Recomputes the calibration from this drive; a new or changed result goes to the keeper. */
    boolean updateCalibration() {
        String before = motion.calibrated ? motion.factors() : "";
        boolean ok = motion.calibrate();
        if (ok && (!calFromDrive || !before.equals(motion.factors()))) {
            calFromDrive = true;
            calLoaded = true;
            try {
                writeFile(motion.format().getBytes("US-ASCII"), CAL_TMP, CAL_OUT);
            } catch (IOException e) {
                log("motion calibration not handed over: " + e);
            }
            if (before.length() > 0 && !before.equals(motion.factors()))
                log("motion calibration changed from " + before);
        }
        motionState();
        return ok;
    }

    /** Logs the calibration state when it changes, and publishes it for the evidence collector. */
    private void motionState() {
        String d = motion.describe();
        String key = motion.calibrated ? motion.factors() + motion.source : "uncalibrated " + motion.reason;
        if (!key.equals(calLogged)) {
            calLogged = key;
            log(d);
        }
        try {
            writeFile((d + "\n").getBytes("US-ASCII"), MOTION_STATE_TMP, MOTION_STATE);
        } catch (IOException ignored) {
            // Evidence only.
        }
    }

    /* ---------------- probe ---------------- */

    private void logProbe() {
        int hf, mf, kombi, general;
        long v = validAt(System.currentTimeMillis());
        synchronized (state) {
            hf = hfUpdates; mf = mfUpdates; kombi = kombiUpdates; general = generalUpdates;
            hfUpdates = mfUpdates = kombiUpdates = generalUpdates = 0;
        }
        log("probe updates/min high=" + hf + " mid=" + mf + " kombi=" + kombi + " general=" + general
            + " valid=0x" + Long.toHexString(v) + " (" + bits(v) + "/" + SIGNAL_COUNT + ")");
        String m = motionReport();
        if (m != null) log(m);
        if (!motion.calibrated) log("motion calibration progress: " + motion.progress());
    }

    static int bits(long v) {
        int n = 0;
        for (; v != 0; v &= v - 1) n++;
        return n;
    }

    /** One high-frequency record: speed m/s, accelerations, yaw rate, steering (raw DSI units). */
    void motionSample(float speedMs, float aLong, float aLat, float yaw, float steer, long now) {
        synchronized (state) {
            if (lastSpeedMs >= 0f && now > lastSpeedAt && now - lastSpeedAt <= 500L && speedMs > 3f) {
                double dvdt = (speedMs - lastSpeedMs) * 1000.0 / (now - lastSpeedAt);
                if (Math.abs(dvdt) > 0.5) {
                    mLongXY += aLong * dvdt;
                    mLongXX += dvdt * dvdt;
                    mLongN++;
                }
            }
            lastSpeedMs = speedMs;
            lastSpeedAt = now;
            if (speedMs > 5f) {
                double x = speedMs * yaw * Math.PI / 180.0;
                if (Math.abs(x) > 1.0) {
                    mLatXY += aLat * x;
                    mLatXX += x * x;
                    mLatN++;
                    mSteerYaw += steer * yaw;
                }
                if (Math.abs(yaw) > Math.abs(turnYaw)) {
                    turnYaw = yaw; turnLat = aLat; turnSteer = steer;
                }
            }
        }
    }

    String motionReport() {
        synchronized (state) {
            if (mLongN == 0 && mLatN == 0) return null;
            String r = "motion check n_long=" + mLongN + " k_long=" + ratio(mLongXY, mLongXX)
                + " n_lat=" + mLatN + " k_lat=" + ratio(mLatXY, mLatXX)
                + " steer_vs_yaw=" + (mSteerYaw > 0 ? "same" : mSteerYaw < 0 ? "opposite" : "none")
                + " strongest_turn yaw=" + turnYaw + " lat=" + turnLat + " steer=" + turnSteer;
            turnYaw = turnLat = turnSteer = 0f;
            return r;
        }
    }

    static String ratio(double xy, double xx) {
        if (xx <= 0.0) return "n/a";
        return Float.toString((float)(xy / xx));
    }

    /** Field name = view state/reason for every CarViewOption field of a DSI view-options record. */
    static String viewOptions(Object record) {
        StringBuffer b = new StringBuffer();
        if (record == null) return "null";
        java.lang.reflect.Field[] fields = record.getClass().getFields();
        for (int i = 0; i < fields.length; i++) {
            try {
                Object o = fields[i].get(record);
                if (!(o instanceof CarViewOption)) continue;
                CarViewOption c = (CarViewOption)o;
                if (b.length() > 0) b.append(' ');
                b.append(fields[i].getName()).append('=').append(c.state).append('/').append(c.reason);
            } catch (Throwable t) {
                // Optional detail.
            }
        }
        return b.toString();
    }

    private boolean allBound() {
        return kombiBound && generalBound && dynamicBound && bluetoothBound && soundBound && modelDone;
    }

    private boolean modelDone;
    private int modelTries;

    /**
     * Reads the car model once from the stock ISysConstManager (the values the
     * stock car-picture mapper uses) and writes it to /tmp/pcm4-car-model. A
     * coding that is not read yet (class 0) is retried for about a minute,
     * then "Porsche" is written.
     */
    private boolean readModel() {
        try {
            ServiceReference[] refs = services.getServiceReferences(ISysConstManager.class);
            ISysConstManager manager = null;
            for (int i = 0; refs != null && i < refs.length && manager == null; i++) {
                Object service = services.getService(refs[i]);
                if (service instanceof ISysConstManager) manager = (ISysConstManager)service;
            }
            int cls = manager == null ? 0 : manager.getSysConst(466);
            if (cls == 0 && ++modelTries < 30) return false;
            int der = manager == null ? 0 : manager.getSysConst(467);
            int sup = manager == null ? 0 : manager.getSysConst(468);
            Coding coding = manager == null ? null : manager.getCarCoding();
            int gen = coding == null ? 0 : coding.getCarGeneration();
            String model = modelName(cls, gen, der, sup);
            writeFile(((model == null ? "Porsche" : model) + "\n").getBytes("UTF-8"), MODEL_TMP, MODEL_OUT);
            log("car model " + (model == null ? "unknown (Porsche)" : model) + " from sysconst class=" + cls
                + " derivate=" + der + " supplement=" + sup + " generation=" + gen
                + (coding == null ? "" : " (coding class=" + coding.getCarClass() + " derivate="
                    + coding.getCarDerivate() + " supplement=" + coding.getCarDerivateSupplement() + ")"));
            return true;
        } catch (Throwable t) {
            if (++modelTries >= 30) {
                log("car model not read: " + t);
                return true;
            }
            return false;
        }
    }

    /**
     * The exact model, as the stock picture mapper decodes it
     * (com.elektrobit.hmi.widgets.core.CarModelAndTypeMapper.init: sys consts
     * 466 class, 467 derivate, 468 supplement), plus the Panamera
     * (SysConstManagerPorsche.isPanamera: class 6, fastback or estate), which
     * the mapper leaves to the 911 branch. null: not a known Porsche coding.
     */
    static String modelName(int cls, int gen, int der, int sup) {
        switch (cls) {
        case 4:
            if (der == 4) return sup == 5 ? "Cayman GT4" : "Cayman";
            if (der == 5) return "Boxster";
            if (der == 6) return "Macan";
            return null;
        case 5:
            return der == 6 && sup == 3 ? "Cayenne Turbo" : "Cayenne";
        case 6:
            if (der == 3) return "Panamera";
            if (der == 2) return "Panamera Sport Turismo";
            switch (sup) {
            case 2: return "911 Targa";
            case 3: return der == 4 ? "911 Turbo" : "911 Turbo Cabriolet";
            case 4: return "911 GT3";
            case 5: return "911 GT2 RS";
            case 6: return "911 GT3 Touring";
            case 7: return "911 GT3 RS";
            default: return der == 4 ? "911" : "911 Cabriolet";
            }
        default:
            return null;
        }
    }

    private void bindMissing() {
        if (!kombiBound) kombiBound = bind("DSICarKombi", DSICarKombi.class,
            DSICarKombiListener.class, new Kombi(), KOMBI_ATTRS);
        if (!generalBound) generalBound = bind("DSIGeneralVehicleStates", DSIGeneralVehicleStates.class,
            DSIGeneralVehicleStatesListener.class, new General(), GENERAL_ATTRS);
        if (!dynamicBound) dynamicBound = bind("DSICarVehicleStates", DSICarVehicleStates.class,
            DSICarVehicleStatesListener.class, new Dynamic(), DYNAMIC_ATTRS);
        if (!bluetoothBound) bluetoothBound = bind("DSIBluetooth", DSIBluetooth.class,
            DSIBluetoothListener.class, new Bluetooth(), BLUETOOTH_ATTRS);
        if (!soundBound) soundBound = bind("DSISound", DSISound.class,
            DSISoundListener.class, new Sound(), SOUND_ATTRS);
        if (!modelDone) modelDone = readModel();
    }

    /** Printable, without quotes or backslashes (it goes into JSON and iap2.cfg), at most 32 chars. */
    static String cleanName(String name) {
        if (name == null) return null;
        StringBuffer b = new StringBuffer();
        for (int i = 0; i < name.length() && b.length() < NAME_MAX_CHARS; i++) {
            char c = name.charAt(i);
            if (c < 0x20 || c == 0x7f || c == '"' || c == '\\' || Character.isISOControl(c)) continue;
            if (c >= 0xd800 && c <= 0xdfff) continue; // no supplementary characters (Java 1.4 API only)
            b.append(c);
        }
        String out = b.toString().trim();
        return out.length() == 0 ? null : out;
    }

    private static String writtenName;
    private static int writtenAmplifier = -1;

    /** The stock tone app's name for a DSISound amplifier type (AmplifierVariant). */
    static String amplifierName(int type) {
        switch (type) {
        case 1: return "Basic Sound";
        case 2: return "Basic Plus Sound";
        case 3: case 18: return "Standard Sound";
        case 4: return "Premium Sound B&O";
        case 17: return "Premium Sound BOSE";
        case 19: return "Premium BOSE Porsche";
        case 21: return "Advanced Sound";
        case 23: return "Advanced Burmester Porsche";
        default: return "unknown";
        }
    }

    /** The two Porsche surround amplifiers (stock AmplifierVariant.isAmplifierPorscheSurround). */
    static boolean surroundAmplifier(int type) {
        return type == 19 || type == 23;
    }

    static synchronized void writeAmplifier(int type) {
        if (type < 0 || type == writtenAmplifier) return;
        try {
            writeFile((type + "\n").getBytes("UTF-8"), AMP_TMP, AMP_OUT);
            writtenAmplifier = type;
            log("amplifier " + type + " (" + amplifierName(type) + ")"
                + (surroundAmplifier(type) ? ": 5.1 buffered music offered" : ": stereo buffered music only"));
        } catch (IOException e) {
            log("amplifier not written: " + e);
        }
    }

    /** terminalmode BTDSIController.updateUserFriendlyName (via Pcm4acBluetoothProbe). */
    public static void bluetoothName(String raw, int valid) {
        if (valid == ATTR_VALID) writeName(raw);
    }

    static synchronized void writeName(String raw) {
        String name = cleanName(raw);
        if (name == null || name.equals(writtenName)) return;
        try {
            writeFile((name + "\n").getBytes("UTF-8"), NAME_TMP, NAME_OUT);
            writtenName = name;
            // The name may carry the owner's name: log only its length.
            log("Bluetooth name received (" + name.length() + " chars)");
        } catch (IOException e) {
            log("Bluetooth name not written: " + e);
        }
    }

    private boolean bind(String label, Class service, Class listenerType, DSIListener listener, int[] attrs) {
        try {
            ServiceReference[] refs = services.getServiceReferences(service);
            if (refs == null) return false;
            for (int i = 0; i < refs.length; i++) {
                Object dsi = services.getService(refs[i]);
                if (!(dsi instanceof DSIBase)) continue;
                services.registerDSIListener(0, listenerType.getName(), listener);
                ((DSIBase)dsi).setNotification(attrs, listener);
                log(label + " bound");
                return true;
            }
        } catch (Throwable t) {
            log(label + " bind failed: " + t);
        }
        return false;
    }

    /** "PVD1" + CMD_VEHICLE payload. */
    byte[] snapshot(long now) {
        int valid = 0, speed = 0, gear = 0, range = 0, temp = 0, warn = 0;
        synchronized (state) {
            if (speedCms >= 0 && now >= speedAt && now - speedAt <= SPEED_FRESH_MS) {
                valid |= VALID_SPEED;
                speed = speedCms;
            } else if (standstill) {
                valid |= VALID_SPEED;
            }
            if (reverse == 1) { valid |= VALID_GEAR; gear = GEAR_REVERSE; }
            else if (transGear > 0) { valid |= VALID_GEAR; gear = transGear; }
            /* r6: "not reverse" alone is not Drive (a parked car was reported as D);
             * without the transmission mode the gear stays unknown ($PASCD 'U'). */
            int r = rangeKmTotal > 0 ? rangeKmTotal : rangeKm1;
            /* r6: the trip computer reports 0 km until it has a value; that is
             * not a range, so nothing is sent for it. */
            if (r > 0) { valid |= VALID_RANGE; range = r; }
            if (tempDc != Integer.MIN_VALUE) { valid |= VALID_TEMP; temp = tempDc; }
            if (fuelWarning >= 0) { valid |= VALID_WARNING; warn = fuelWarning; }
        }
        return encode(valid, speed, gear, range, temp, warn, now);
    }

    static byte[] encode(int valid, int speedCms, int gear, int rangeKm, int tempDc, int warn, long now) {
        byte[] p = new byte[18];
        p[0] = 'P'; p[1] = 'V'; p[2] = 'D'; p[3] = '1';
        p[4] = 1;
        p[5] = (byte)valid;
        p[6] = (byte)speedCms; p[7] = (byte)(speedCms >> 8);
        p[8] = (byte)gear;
        p[9] = (byte)rangeKm; p[10] = (byte)(rangeKm >> 8);
        p[11] = (byte)tempDc; p[12] = (byte)(tempDc >> 8);
        p[13] = (byte)warn;
        int ms = (int)now;
        p[14] = (byte)ms; p[15] = (byte)(ms >> 8); p[16] = (byte)(ms >> 16); p[17] = (byte)(ms >> 24);
        return p;
    }

    static String describe(byte[] p) {
        return "snapshot valid=0x" + Integer.toHexString(p[5] & 0xFF)
            + " speed=" + ((p[6] & 0xFF) | (p[7] & 0xFF) << 8) + " gear=" + p[8]
            + " range=" + ((p[9] & 0xFF) | (p[10] & 0xFF) << 8)
            + " temp=" + (short)((p[11] & 0xFF) | (p[12] & 0xFF) << 8) + " warn=" + p[13];
    }

    static int speedToCms(float value, int unit) {
        double kmh = unit == UNIT_IMPERIAL ? value * 1.609344 : value;
        long cms = Math.round(kmh * 100000.0 / 3600.0);
        return cms < 0 ? 0 : (int)Math.min(cms, 65535L);
    }

    static int distanceToKm(double value, int unit) {
        double km = unit == UNIT_IMPERIAL ? value * 1.609344 : value;
        long r = Math.round(km);
        return r < 0 ? 0 : (int)Math.min(r, 65535L);
    }

    static int tempToDc(float value, int unit) {
        double c = unit == UNIT_IMPERIAL ? (value - 32.0) * 5.0 / 9.0 : value;
        return (int)Math.round(c * 10.0);
    }

    static void write(byte[] p) throws IOException {
        writeFile(p, TMP, OUT);
    }

    static void writeFile(byte[] p, File tmp, File out) throws IOException {
        if (!renameWarned) {
            FileOutputStream stream = new FileOutputStream(tmp);
            try {
                stream.write(p);
            } finally {
                stream.close();
            }
            if (tmp.renameTo(out)) return;
            tmp.delete();
            // A18 on the car: rename fails on this VM. From then on write in
            // place (one small write() through the QNX resource manager; the
            // readers check magic and length anyway).
            renameWarned = true;
            log("rename unavailable; writing " + out.getName() + " in place");
        }
        // 0.6.3: never delete first. Overwrite from offset 0, then cut to the
        // new length, so the file is never absent between updates.
        RandomAccessFile direct = new RandomAccessFile(out.getPath(), "rw");
        try {
            direct.seek(0);
            direct.write(p);
            if (direct.length() != p.length) direct.setLength(p.length);
        } finally {
            direct.close();
        }
    }

    private static boolean renameWarned;

    static void log(String text) {
        try {
            FileOutputStream out = new FileOutputStream(LOG.getPath(), LOG.length() < 16384);
            try {
                out.write((System.currentTimeMillis() + " " + text + "\n").getBytes());
            } finally {
                out.close();
            }
        } catch (Throwable ignored) {
            // Evidence is optional.
        }
    }

    /* ---------------- listeners (adapters generated from the stock interfaces) ---------------- */

    final class Bluetooth extends Pcm4acBluetoothAdapter {
        public void updateUserFriendlyName(String name, int valid) {
            if (valid == ATTR_VALID) writeName(name);
        }
    }

    /** DSISound: only the active amplifier's capabilities (type). */
    final class Sound extends Pcm4acSoundAdapter {
        public void updateActiveAmplifierCapabilities(AmplifierCapabilities c, int valid) {
            if (valid == ATTR_VALID && c != null) writeAmplifier(c.amplifier);
        }
    }

    final class Kombi extends Pcm4acKombiAdapter {
        public void updateBCTotalCurrentRange(CarBCDistance d, int valid) {
            boolean ok = valid == ATTR_VALID && d != null && d.distanceValueState == BC_VALID;
            synchronized (state) {
                rangeKmTotal = ok ? distanceToKm(d.distanceValue, d.distanceUnit) : -1;
                kombiUpdates++;
            }
            if (ok) put(S_RANGE, distanceKm(d), System.currentTimeMillis());
            else if (rangeKm1 < 0) clear(S_RANGE);
        }

        public void updateBCCurrentRange1(CarBCCurrentRange r, int valid) {
            boolean ok = valid == ATTR_VALID && r != null && r.state == BC_VALID;
            synchronized (state) {
                rangeKm1 = ok ? distanceToKm(r.currentRangeValue, r.currentRangeUnit) : -1;
                kombiUpdates++;
            }
            if (ok && rangeKmTotal < 0) put(S_RANGE, (float)distanceToKm(r.currentRangeValue, r.currentRangeUnit),
                                            System.currentTimeMillis());
        }

        /* Stock trusts the DSI valid flag alone; CarBCTemperature.state is unset on some cars. */
        public void updateBCOutsideTemperature(CarBCTemperature t, int valid) {
            boolean ok = valid == ATTR_VALID && t != null;
            synchronized (state) {
                tempDc = ok ? tempToDc(t.temperatureValue, t.temperatureUnit) : Integer.MIN_VALUE;
                kombiUpdates++;
            }
            if (ok) put(S_OUTSIDE_TEMP, tempC(t), System.currentTimeMillis());
            else clear(S_OUTSIDE_TEMP);
        }

        public void updateBCTotalDistance(CarBCDistance d, int valid) {
            synchronized (state) { kombiUpdates++; }
            if (valid == ATTR_VALID && d != null && d.distanceValueState == BC_VALID)
                put(S_ODOMETER, distanceKm(d), System.currentTimeMillis());
            else clear(S_ODOMETER);
        }

        public void updateBCTankLevel1(BCTankLevel t, int valid) {
            synchronized (state) { kombiUpdates++; }
            if (valid == ATTR_VALID && t != null && t.state == BC_VALID)
                put(S_FUEL_LEVEL, t.tankLevelValue, System.currentTimeMillis());
            else clear(S_FUEL_LEVEL);
        }

        public void updateBCOilTemperatureValue(CarBCTemperature t, int valid) {
            synchronized (state) { kombiUpdates++; }
            if (valid == ATTR_VALID && t != null && t.state == BC_VALID)
                put(S_OIL_TEMP, tempC(t), System.currentTimeMillis());
            else clear(S_OIL_TEMP);
        }

        public void updateBCCoolantTemperature(CarBCTemperature t, int valid) {
            synchronized (state) { kombiUpdates++; }
            if (valid == ATTR_VALID && t != null && t.state == BC_VALID)
                put(S_COOLANT_TEMP, tempC(t), System.currentTimeMillis());
            else clear(S_COOLANT_TEMP);
        }

        public void updateBCMaxValues(BCMaxValues m, int valid) {
            long now = System.currentTimeMillis();
            synchronized (state) { kombiUpdates++; }
            if (valid != ATTR_VALID || m == null) {
                for (int s = S_MAX_LAT_LEFT; s <= S_MAX_SPEED; s++) clear(s);
                return;
            }
            if (!loggedMaxUnit && m.maxLeftLateralAcceleration != null) {
                loggedMaxUnit = true;
                log("probe max-g unit=" + m.maxLeftLateralAcceleration.accelerationUnit);
            }
            putAcceleration(S_MAX_LAT_LEFT, m.maxLeftLateralAcceleration, now);
            putAcceleration(S_MAX_LAT_RIGHT, m.maxRightLateralAcceleration, now);
            putAcceleration(S_MAX_LONG_POS, m.maxPosLongitudinalAcceleration, now);
            putAcceleration(S_MAX_LONG_NEG, m.maxNegLongitudinalAcceleration, now);
            if (m.maxSpeed != null && m.maxSpeed.speedValueState == BC_VALID) put(S_MAX_SPEED, speedKmh(m.maxSpeed), now);
            else clear(S_MAX_SPEED);
        }
    }

    final class General extends Pcm4acGeneralAdapter {
        public void updateReverseGear(boolean on, int valid) {
            synchronized (state) { reverse = valid == ATTR_VALID ? (on ? 1 : 0) : -1; generalUpdates++; }
            if (valid == ATTR_VALID) putBool(S_REVERSE, on, System.currentTimeMillis());
            else clear(S_REVERSE);
        }

        public void updateVehicleStandstill(boolean on, int valid) {
            synchronized (state) { standstill = valid == ATTR_VALID && on; generalUpdates++; }
            if (valid == ATTR_VALID) putBool(S_STANDSTILL, on, System.currentTimeMillis());
            else clear(S_STANDSTILL);
        }

        public void updateParkingBrake(boolean on, int valid) {
            synchronized (state) { generalUpdates++; }
            if (valid == ATTR_VALID) putBool(S_PARKING_BRAKE, on, System.currentTimeMillis());
            else clear(S_PARKING_BRAKE);
        }

        public void updateTankInfo(TankInfo t, int valid) {
            boolean ok = valid == ATTR_VALID && t != null;
            synchronized (state) { fuelWarning = ok ? (t.fuelWarning ? 1 : 0) : -1; generalUpdates++; }
            if (ok) putBool(S_FUEL_WARNING, t.fuelWarning, System.currentTimeMillis());
            else clear(S_FUEL_WARNING);
        }

        public void updateAutomaticGearShiftTransMode(int mode, int valid) {
            int g = -1;
            if (valid == ATTR_VALID) {
                if (mode == DSICarVehicleStates.GEARTRANSMISSIONMODE_POSITION_P) g = GEAR_PARK;
                else if (mode == DSICarVehicleStates.GEARTRANSMISSIONMODE_POSITION_R) g = GEAR_REVERSE;
                else if (mode == DSICarVehicleStates.GEARTRANSMISSIONMODE_POSITION_N) g = GEAR_NEUTRAL;
                else if (mode >= DSICarVehicleStates.GEARTRANSMISSIONMODE_POSITION_D
                        && mode <= DSICarVehicleStates.GEARTRANSMISSIONMODE_POSITION_OFFROAD) g = GEAR_DRIVE;
            }
            synchronized (state) { transGear = g; generalUpdates++; }
        }
    }

    final class Dynamic extends Pcm4acVehicleStatesAdapter {
        public void updateDynamicVehicleInfoHighFrequent(DynamicVehicleInfoHighFrequent d, int valid) {
            long now = System.currentTimeMillis();
            CarBCSpeed s = null;
            if (valid == ATTR_VALID && d != null) {
                s = d.realVehicleSpeed != null && d.realVehicleSpeed.speedValueState == BC_VALID
                    ? d.realVehicleSpeed : d.vehicleSpeed;
            }
            synchronized (state) {
                hfUpdates++;
                if (s == null || s.speedValueState != BC_VALID) {
                    speedCms = -1;
                } else {
                    speedCms = speedToCms(s.speedValue, s.speedUnit);
                    speedAt = now;
                }
            }
            if (valid != ATTR_VALID || d == null) return;     // high-frequency values go stale by themselves
            float speedMs = -1f;
            if (s != null && s.speedValueState == BC_VALID) {
                float kmh = speedKmh(s);
                put(S_SPEED, kmh, now);
                speedMs = kmh / 3.6f;
                motionSample(speedMs, d.longitudinalAcceleration, d.lateralAcceleration, d.yawRate, d.wheelAngle, now);
            }
            motion.sample(now, speedMs, d.longitudinalAcceleration, d.lateralAcceleration, d.yawRate);
            put(S_ACC_LONG, d.longitudinalAcceleration, now);
            put(S_ACC_LAT, d.lateralAcceleration, now);
            put(S_YAW, d.yawRate, now);
            put(S_RPM, d.engineSpeed, now);
            put(S_TORQUE, d.currentTorque, now);
            put(S_POWER, d.currentOutputPower, now);
            put(S_BOOST_ABS, d.absChargingAirPressure, now);
            put(S_BOOST_REL, d.relChargingAirPressure, now);
            put(S_BRAKE_PRESSURE, d.brakePressure, now);
            put(S_ACCEL_PEDAL, d.acceleratorPosition, now);
            put(S_STEERING, d.wheelAngle, now);
            put(S_WHEEL_FL, d.espWheelVelocityFrontLeft, now);
            put(S_WHEEL_FR, d.espWheelVelocityFrontRight, now);
            put(S_WHEEL_RL, d.espWheelVelocityRearLeft, now);
            put(S_WHEEL_RR, d.espWheelVelocityRearRight, now);
            put(S_TORQUE_FL, d.torqueDistributionFrontLeft, now);
            put(S_TORQUE_FR, d.torqueDistributionFrontRight, now);
            put(S_TORQUE_RL, d.torqueDistributionRearLeft, now);
            put(S_TORQUE_RR, d.torqueDistributionRearRight, now);
            put(S_AWD_TORQUE, d.allWheelDriveTorque, now);
            put(S_OVERSTEER, d.espOversteering, now);
            put(S_UNDERSTEER, d.espUndersteering, now);
            put(S_POWERMETER, d.powermeter, now);
            put(S_SHIFT_LIGHT, d.shiftLight, now);
        }

        public void updateDynamicVehicleInfoMidFrequent(DynamicVehicleInfoMidFrequent d, int valid) {
            long now = System.currentTimeMillis();
            synchronized (state) { mfUpdates++; }
            if (valid != ATTR_VALID || d == null) {
                for (int s = S_GEAR; s <= S_TYRE_RR; s++) clear(s);
                clear(S_BRAKING); clear(S_CLUTCH); clear(S_ACC_ACTIVE);
                return;
            }
            put(S_GEAR, d.currentGear, now);
            put(S_GEAR_RECOMMENDED, d.recommendedGear, now);
            put(S_GEARBOX_TEMP, d.gearboxOilTemperature, now);
            put(S_BATTERY_V, d.batteryVoltage, now);
            put(S_TYRE_FL, d.tirePressureFrontLeft, now);
            put(S_TYRE_FR, d.tirePressureFrontRight, now);
            put(S_TYRE_RL, d.tirePressureRearLeft, now);
            put(S_TYRE_RR, d.tirePressureRearRight, now);
            putBool(S_BRAKING, d.driverIsBraking, now);
            put(S_CLUTCH, d.clutch, now);
            putBool(S_ACC_ACTIVE, d.aCCIsActive, now);
        }

        public void updateDynamicVehicleInfoHighFrequentViewOptions(DynamicVehicleInfoHighFrequentViewOptions o, int valid) {
            if (loggedHfView) return;
            loggedHfView = true;
            log("probe high-frequency view valid=" + valid + ": " + viewOptions(o));
        }

        public void updateDynamicVehicleInfoMidFrequentViewOptions(DynamicVehicleInfoMidFrequentViewOptions o, int valid) {
            if (loggedMfView) return;
            loggedMfView = true;
            log("probe mid-frequency view valid=" + valid + ": " + viewOptions(o));
        }

        public void updateSemiStaticVehicleDataViewOptions(SemiStaticDataViewOptions o, int valid) {
            if (loggedSemiView) return;
            loggedSemiView = true;
            log("probe semi-static view valid=" + valid + ": " + viewOptions(o));
        }

        public void updateSemiStaticVehicleData(SemiStaticVehicleData d, int valid) {
            if (loggedSemi || d == null || valid != ATTR_VALID) return;
            loggedSemi = true;
            log("probe semi-static maxPower=" + d.maxOutputPower + " maxTorque=" + d.maxTorque
                + " displacement=" + d.engineDisplacement + " maxBoost=" + d.maxChargingAirPressure
                + " injection=" + d.typeOfInjectionSystem);
        }
    }
}
