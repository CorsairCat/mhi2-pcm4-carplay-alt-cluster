package local.pcm4;

import java.lang.reflect.Method;
import java.lang.reflect.Modifier;
import java.util.jar.JarFile;
import java.util.zip.ZipEntry;

/** Host test: java local.pcm4.Pcm4acVehicleDataTest OUT.jar */
public final class Pcm4acVehicleDataTest {
    static void check(boolean ok, String what) {
        if (!ok) throw new AssertionError(what);
    }

    static byte[] entry(JarFile jar, String name) throws Exception {
        ZipEntry e = jar.getEntry(name);
        check(e != null, "missing " + name);
        java.io.InputStream in = jar.getInputStream(e);
        try {
            return in.readAllBytes();
        } finally {
            in.close();
        }
    }

    static double field(String text, String key) {
        int a = text.indexOf(key) + key.length(), b = text.indexOf(' ', a);
        return Double.parseDouble(text.substring(a, b < 0 ? text.length() : b));
    }

    static int le32(byte[] p, int o) {
        return (p[o] & 255) | (p[o + 1] & 255) << 8 | (p[o + 2] & 255) << 16 | (p[o + 3] & 255) << 24;
    }

    static float f32(byte[] p, int o) {
        return Float.intBitsToFloat(le32(p, o));
    }

    static boolean close(double a, double b) {
        return Math.abs(a - b) < 1e-3;
    }

    /**
     * A simulated drive at DSI's rate (125 ms +- jitter): true longitudinal
     * acceleration a(t), speed v = integral, yaw rate w(t) in rad/s, lateral = v*w.
     * DSI reports them in the given units and signs (accUnit 1 = m/s^2, 1/G = g).
     */
    static Pcm4acVehicleMotion drive(Pcm4acVehicleMotion m, double accUnit, boolean yawDeg, int signL, int signA,
                                 int seconds, long seed, int mode) {
        return drive(m, accUnit, accUnit, yawDeg, signL, signA, seconds, seed, mode);
    }

    static Pcm4acVehicleMotion drive(Pcm4acVehicleMotion m, double accUnit, double latUnit, boolean yawDeg, int signL, int signA,
                                 int seconds, long seed, int mode) {
        java.util.Random rnd = new java.util.Random(seed);
        double v = 15.0;
        long t = 100000L;
        double prevT = t / 1000.0;
        while (t < 100000L + seconds * 1000L) {
            t += 125 + rnd.nextInt(25) - 12;
            if (rnd.nextInt(200) == 0) t += 700;                 // an occasional DSI gap
            double sec = t / 1000.0;
            double a = 1.5 * Math.sin(2 * Math.PI * sec / 8.0);
            if (mode == 1) a = Math.abs(a);                      // speeding up only
            v += a * (sec - prevT);
            prevT = sec;
            double w = 0.15 * Math.sin(2 * Math.PI * sec / 11.0);
            double lat = v * w;
            double rawL = signL * a * accUnit + rnd.nextGaussian() * 0.05 * accUnit;
            double rawA = signA * lat * latUnit + rnd.nextGaussian() * 0.05 * latUnit;
            if (mode == 2) rawL = rnd.nextGaussian() * accUnit;   // unrelated to the speed
            if (mode == 3) rawA = 0.4 * rawA;                     // lateral in no known unit
            double yaw = yawDeg ? w * 180.0 / Math.PI : w;
            float kmh = (float)(Math.round(v * 3.6 * 100.0) / 100.0);   // 0.01 km/h steps
            m.sample(t, kmh / 3.6f, (float)rawL, (float)rawA, (float)yaw);
        }
        return m;
    }

    /** A21: window integration, calibration, persistence and the PVM1 writer (Pcm4acVehicleMotion). */
    static void motionTests(String sampleDir) throws Exception {
        /* Box integral: 0 for 100 ms then 10 for 100 ms -> 5 in the window [1000, 1200). */
        Pcm4acVehicleMotion w = new Pcm4acVehicleMotion();
        w.sample(1000L, -1f, 0f, 0f, 0f);
        w.sample(1100L, -1f, 10f, -4f, 2f);
        double[][] r = w.drainRaw(1200L);
        check(r.length == 1 && r[0][0] == 1200 && close(r[0][1], 5) && close(r[0][2], -2) && close(r[0][3], 1),
            "box integral " + r.length);
        /* Uneven samples inside a window are time weighted. */
        w.sample(1250L, -1f, 3f, 3f, 3f);                    // [1200,1400): 50 ms of 10 + 150 ms of 3
        /* The last value is held 500 ms (to 1750), then the windows stop. */
        r = w.drainRaw(3000L);
        check(r.length == 3 && close(r[0][1], (10 * 50 + 3 * 150) / 200.0) && r[1][0] == 1600
            && close(r[1][1], 3) && r[2][0] == 1800 && close(r[2][1], 3), "hold " + r.length);
        check(w.drainRaw(3500L).length == 0, "nothing after the hold (gap)");
        w.sample(4150L, -1f, 1f, 1f, 1f);                    // 50 ms in [4000,4200): dropped
        r = w.drainRaw(4300L);
        check(r.length == 0, "short window dropped");
        r = w.drainRaw(4400L);
        check(r.length == 1 && r[0][0] == 4400 && close(r[0][1], 1), "next window kept");
        /* Clock stepped back: start over, nothing bogus. */
        w.sample(4500L, -1f, 2f, 2f, 2f);
        w.sample(2000L, -1f, 2f, 2f, 2f);
        check(w.drainRaw(2100L).length == 0, "clock step back");
        /* 7-8 jittered samples a second of a 1 Hz sine: contiguous 200 ms windows of the sine's mean. */
        Pcm4acVehicleMotion s = new Pcm4acVehicleMotion();
        long t = 10000L;
        java.util.ArrayList all = new java.util.ArrayList();
        for (int i = 0; i < 80; i++) {
            t += 125 + (i % 3 == 0 ? 12 : -6);
            s.sample(t, -1f, (float)Math.sin(t / 1000.0 * 2 * Math.PI), 0f, 0f);
            if (i % 8 == 7) {                                   // drained about once a second, as the writer does
                r = s.drainRaw(t);
                check(r.length <= Pcm4acVehicleMotion.KEEP, "bounded queue");
                for (int j = 0; j < r.length; j++) all.add(r[j]);
            }
        }
        check(all.size() >= 45, "windows " + all.size());
        for (int i = 1; i < all.size(); i++) {
            double[] x = (double[])all.get(i), y = (double[])all.get(i - 1);
            check(x[0] - y[0] == 200, "contiguous windows");
            /* The box mean of sin over [e-200, e) in closed form, within the zero-order-hold error. */
            double e = x[0] / 1000.0, mean = (Math.cos(2 * Math.PI * (e - 0.2)) - Math.cos(2 * Math.PI * e)) / (2 * Math.PI * 0.2);
            check(Math.abs(x[1] - mean) < 0.45, "window mean " + x[1] + " vs " + mean);
        }

        /* Uncalibrated: no file at all, and windows do not pile up for later. */
        Pcm4acVehicleMotion m = new Pcm4acVehicleMotion();
        m.sample(1000L, 10f, 1f, 1f, 1f);
        check(m.encode(1500L) == null && !m.calibrated, "uncalibrated writes nothing");

        /* Calibration from simulated drives: both acceleration units, both yaw units, both signs. */
        Object[][] cases = {
            { new Double(1.0), Boolean.TRUE, new Integer(1), new Integer(1) },
            { new Double(1 / Pcm4acVehicleMotion.G), Boolean.FALSE, new Integer(-1), new Integer(-1) },
            { new Double(1.0), Boolean.FALSE, new Integer(1), new Integer(-1) },
            { new Double(1 / Pcm4acVehicleMotion.G), Boolean.TRUE, new Integer(-1), new Integer(1) },
        };
        for (int i = 0; i < cases.length; i++) {
            double unit = ((Double)cases[i][0]).doubleValue();
            boolean deg = ((Boolean)cases[i][1]).booleanValue();
            int sl = ((Integer)cases[i][2]).intValue(), sa = ((Integer)cases[i][3]).intValue();
            Pcm4acVehicleMotion c = drive(new Pcm4acVehicleMotion(), unit, deg, sl, sa, 150, 11 + i, 0);
            check(c.calibrate(), "case " + i + ": " + c.reason + " / " + c.progress());
            check(close(c.accScale, unit == 1.0 ? 1.0 : Pcm4acVehicleMotion.G) && close(c.yawScale, deg ? 1.0 : Pcm4acVehicleMotion.RAD_TO_DEG)
                && c.signLong == sl && c.signLat == sa && c.signYaw == 1 && c.nLong >= 30 && c.nLat >= 30, "case " + i + ": " + c.describe());
            check(Pcm4acVehicleMotion.near(c.kLong * c.accScale) && Pcm4acVehicleMotion.near(c.kLat * c.latScale), c.describe());
        }
        /* 0.6.12: longitudinal m/s^2 with lateral g and yaw deg/s (the US 0.6.11 drive), and the reverse. */
        Pcm4acVehicleMotion mixed = drive(new Pcm4acVehicleMotion(), 1.0, 1 / Pcm4acVehicleMotion.G, true, 1, 1, 150, 21, 0);
        check(mixed.calibrate() && close(mixed.accScale, 1.0) && close(mixed.latScale, Pcm4acVehicleMotion.G)
            && close(mixed.yawScale, 1.0), "mixed units: " + mixed.reason + " / " + mixed.describe());
        check(mixed.factors().equals("long_scale=1.0 long_sign=1 lat_scale=9.80665 lat_sign=1 yaw_scale=1.0 yaw_sign=1"), mixed.factors());
        Pcm4acVehicleMotion mixedBack = new Pcm4acVehicleMotion();
        check(mixedBack.load(mixed.format(), "saved") && mixedBack.factors().equals(mixed.factors()), "mixed round trip");
        mixedBack.sample(1000L, 10f, 0.5f, 0.25f, 3f);
        byte[] mp = mixedBack.encode(1450L);
        check(mp != null && Math.abs(f32(mp, 16) - 0.5) < 1e-3 && Math.abs(f32(mp, 20) - 2.452) < 1e-3
            && Math.abs(f32(mp, 24) - 3.0) < 1e-3, "mixed output: lateral g converted, long kept");
        Pcm4acVehicleMotion reverse = drive(new Pcm4acVehicleMotion(), 1 / Pcm4acVehicleMotion.G, 1.0, false, -1, 1, 150, 22, 0);
        check(reverse.calibrate() && close(reverse.accScale, Pcm4acVehicleMotion.G) && close(reverse.latScale, 1.0)
            && close(reverse.yawScale, Pcm4acVehicleMotion.RAD_TO_DEG), "reverse units: " + reverse.reason);
        /* Too few intervals: nothing. */
        Pcm4acVehicleMotion few = drive(new Pcm4acVehicleMotion(), 1.0, true, 1, 1, 20, 5, 0);
        check(!few.calibrate() && !few.calibrated && few.reason.indexOf("< 30") >= 0 && few.encode(200000L) == null, few.reason);
        /* Inconsistent drives are rejected. */
        Pcm4acVehicleMotion oneWay = drive(new Pcm4acVehicleMotion(), 1.0, true, 1, 1, 150, 6, 1);
        check(!oneWay.calibrate() && oneWay.reason.indexOf("one direction") >= 0, "one way: " + oneWay.reason);
        Pcm4acVehicleMotion noise = drive(new Pcm4acVehicleMotion(), 1.0, true, 1, 1, 150, 7, 2);
        check(!noise.calibrate() && !noise.calibrated, "noise: " + noise.reason);
        Pcm4acVehicleMotion odd = drive(new Pcm4acVehicleMotion(), 1.0, true, 1, 1, 150, 8, 3);
        check(!odd.calibrate() && odd.reason.indexOf("matches neither") >= 0, "odd lat: " + odd.reason);
        /* Regression-level cases: k_long in no unit, ambiguous yaw, a failed update keeps the factors. */
        Pcm4acVehicleMotion.Fit lon = new Pcm4acVehicleMotion.Fit(), dg = new Pcm4acVehicleMotion.Fit(), rd = new Pcm4acVehicleMotion.Fit();
        for (int i = 0; i < 40; i++) {
            double x = (i % 2 == 0 ? 1 : -1) * (0.5 + i * 0.05);
            lon.add(x, 0.4 * x); dg.add(x * 2, x * 2); rd.add(x * 2, x * 2);
        }
        Pcm4acVehicleMotion k = new Pcm4acVehicleMotion();
        check(!k.calibrate(lon, dg, rd) && k.reason.indexOf("neither m/s^2 nor g") >= 0, k.reason);
        Pcm4acVehicleMotion.Fit lon1 = new Pcm4acVehicleMotion.Fit();
        for (int i = 0; i < 40; i++) { double x = (i % 2 == 0 ? 1 : -1) * (0.5 + i * 0.05); lon1.add(x, x); }
        check(!k.calibrate(lon1, dg, rd) && k.reason.equals("yaw unit ambiguous"), k.reason);
        Pcm4acVehicleMotion kept = drive(new Pcm4acVehicleMotion(), 1 / Pcm4acVehicleMotion.G, false, -1, -1, 150, 12, 0);
        check(kept.calibrate(), kept.reason);
        String factors = kept.factors();
        check(!kept.calibrate(new Pcm4acVehicleMotion.Fit(), dg, rd) && kept.calibrated && kept.factors().equals(factors), "failed update keeps");
        check(factors.equals("long_scale=9.80665 long_sign=-1 lat_scale=9.80665 lat_sign=-1 yaw_scale=57.29578 yaw_sign=1"), factors);

        /* Calibrated output: g and rad/s converted, signs applied, ages strictly decreasing, oldest first. */
        Pcm4acVehicleMotion c = new Pcm4acVehicleMotion();
        check(c.load("motion-calibration 1\nlong_scale=9.80665 long_sign=-1\nlat_scale=9.80665 lat_sign=-1\n"
            + "yaw_scale=57.29578 yaw_sign=1\nn_long=50 n_lat=44\n", "saved"), "load");
        c.sample(1000L, 10f, 0.5f, 0.25f, 0.1f);
        byte[] p = c.encode(1450L);
        check(p != null && p.length == 12 + 32 && p[0] == 'P' && p[1] == 'V' && p[2] == 'M' && p[3] == '1'
            && p[4] == 1 && p[5] == 2 && p[6] == 1 && p[7] == 0 && le32(p, 8) == 1, "calibrated PVM1");
        check(le32(p, 12) == 250 && le32(p, 28) == 50, "ages " + le32(p, 12) + "," + le32(p, 28));
        check(close(f32(p, 16), -0.5 * Pcm4acVehicleMotion.G) && close(f32(p, 20), -0.25 * Pcm4acVehicleMotion.G)
            && Math.abs(f32(p, 24) - 0.1 * Pcm4acVehicleMotion.RAD_TO_DEG) < 1e-3, "converted");
        if (sampleDir != null) writeSample(sampleDir + "/pvm1-a.bin", p);
        check(c.encode(1460L) == null, "windows are sent once");
        c.sample(5000L, 10f, 1f, 1f, 1f);
        check(c.encode(9000L) == null, "windows older than 3 s are not sent");
        /* Implausible windows (> 3 g, > 180 deg/s) are left out, the rest is kept. */
        c.sample(20000L, 10f, 0.1f, 0.1f, 0.1f);
        c.sample(20200L, 10f, 0.1f, 0.1f, 5f);                // 286 deg/s
        c.sample(20400L, 10f, 0.1f, 0.1f, 0.1f);
        p = c.encode(20600L);
        check(p != null && p[5] == 2 && le32(p, 8) == 2 && le32(p, 12) == 400 && le32(p, 28) == 0, "implausible dropped");
        /* A full second at DSI's rate: about 5 windows, seq +1, ages 200 ms apart. */
        long tt = 30000L;
        for (int i = 0; i < 9; i++) { tt += 125; c.sample(tt, 10f, 0.1f, -0.05f, 0.02f); }
        p = c.encode(tt + 30);
        check(p != null && p[5] >= 4 && p[5] <= 6 && le32(p, 8) == 3, "one second n=" + (p == null ? -1 : p[5]));
        for (int i = 1; i < p[5]; i++) check(le32(p, 12 + 16 * (i - 1)) - le32(p, 12 + 16 * i) == 200, "200 ms apart");
        if (sampleDir != null) writeSample(sampleDir + "/pvm1-b.bin", p);
        /* The spec's example: seq 7, two windows ending 250 and 50 ms before the write. */
        Pcm4acVehicleMotion ex = new Pcm4acVehicleMotion();
        ex.load(c.format(), "saved");
        for (int i = 0; i < 6; i++) { ex.sample(1000L * i + 100000L, 10f, 0f, 0f, 0f); check(ex.encode(1000L * i + 100300L) != null, "warm-up " + i); }
        ex.sample(200000L, 10f, 0.5f, 0.25f, 0.1f);
        p = ex.encode(200450L);
        byte[] head = { 0x50, 0x56, 0x4d, 0x31, 1, 2, 1, 0, 7, 0, 0, 0, (byte)0xfa, 0, 0, 0 };
        for (int i = 0; i < head.length; i++) check(p[i] == head[i], "spec example byte " + i);
        check(p.length == 44 && le32(p, 28) == 50 && Math.abs(f32(p, 16) + 4.903) < 1e-3 && Math.abs(f32(p, 20) + 2.452) < 1e-3
            && Math.abs(f32(p, 24) - 5.730) < 1e-3, "spec example values");
        if (sampleDir != null) writeSample(sampleDir + "/pvm1-spec.bin", p);

        /* Persistence: contract format, numbers only, round trip, anything odd rejected. */
        String text = kept.format();
        check(text.startsWith("motion-calibration 1\nlong_scale=9.80665 long_sign=-1\nlat_scale=9.80665 lat_sign=-1\n"
            + "yaw_scale=57.29578 yaw_sign=1\nn_long=" + kept.nLong + " n_lat=" + kept.nLat + "\n") && text.length() < 512, text);
        Pcm4acVehicleMotion back = new Pcm4acVehicleMotion();
        check(back.load(text, "saved") && back.factors().equals(kept.factors()) && back.source.equals("saved")
            && back.nLong == kept.nLong && back.nLat == kept.nLat, back.describe());
        check(back.describe().indexOf("state=calibrated source=saved long_scale=9.80665 long_sign=-1") >= 0, back.describe());
        Pcm4acVehicleMotion d1 = drive(new Pcm4acVehicleMotion(), 1.0, true, 1, 1, 150, 11, 0);
        check(d1.calibrate(), d1.reason);
        String one = d1.format();
        Pcm4acVehicleMotion b1 = new Pcm4acVehicleMotion();
        check(b1.load(one, "saved") && b1.accScale == 1.0 && b1.yawScale == 1.0, "m/s^2 deg/s round trip " + one);
        String[] bad = { null, "", "motion-calibration 1\nlong_scale=1\n", text.replace("long_sign=-1", "long_sign=2"),
                         text.replace("long_scale=9.80665", "long_scale=3"), text.replace("n_lat=" + kept.nLat, "n_lat=12"),
                         text.replace("yaw_scale=57.29578", "yaw_scale=x"), text.replace("motion-calibration 1", "motion-calibration 2"),
                         text.replace("lat_scale=9.80665", "lat_scale=2.0"), text.replace("yaw_sign=1", "yaw_sign=0"),
                         text + "garbage\n" };
        for (int i = 0; i < bad.length; i++) {
            Pcm4acVehicleMotion b = new Pcm4acVehicleMotion();
            check(!b.load(bad[i], "saved") && !b.calibrated, "bad calibration " + i);
        }

        /* The motion switch: on by default and when the state is absent or garbled. */
        check(Pcm4acVehicleMotion.motionEnabled(null) && Pcm4acVehicleMotion.motionEnabled("") && Pcm4acVehicleMotion.motionEnabled("x\n"), "default on");
        check(!Pcm4acVehicleMotion.motionEnabled("vehicle=1\neap=0\nmotion=0\n") && Pcm4acVehicleMotion.motionEnabled("motion=1\n")
            && Pcm4acVehicleMotion.motionEnabled("motion=2\n") && !Pcm4acVehicleMotion.motionEnabled(" motion=0 "), "switch");
    }

    static void writeSample(String path, byte[] p) throws Exception {
        java.io.FileOutputStream o = new java.io.FileOutputStream(path);
        try { o.write(p); } finally { o.close(); }
    }

    public static void main(String[] args) throws Exception {
        byte[] p = Pcm4acVehicleData.encode(0x1f, 1389, Pcm4acVehicleData.GEAR_REVERSE, 412, -35, 1, 0x01020304L);
        check(p.length == 18 && p[0] == 'P' && p[3] == '1' && p[4] == 1, "header");
        check((p[6] & 255 | (p[7] & 255) << 8) == 1389, "speed");
        check(p[8] == 2 && (p[9] & 255 | (p[10] & 255) << 8) == 412, "gear/range");
        check((short)(p[11] & 255 | (p[12] & 255) << 8) == -35 && p[13] == 1, "temp/warn");
        check(p[14] == 4 && p[17] == 1, "stamp");
        check(Pcm4acVehicleData.describe(p).equals("snapshot valid=0x1f speed=1389 gear=2 range=412 temp=-35 warn=1"),
            Pcm4acVehicleData.describe(p));
        check(Pcm4acVehicleData.speedToCms(50f, 0) == 1389, "kmh");
        check(Pcm4acVehicleData.speedToCms(31.0686f, 1) == 1389, "mph");
        check(Pcm4acVehicleData.distanceToKm(256.0, 1) == 412, "miles");
        check(Pcm4acVehicleData.tempToDc(-3.5f, 0) == -35 && Pcm4acVehicleData.tempToDc(68f, 1) == 200, "temp");

        check(Pcm4acVehicleData.cleanName(null) == null && Pcm4acVehicleData.cleanName("  \t ") == null, "empty name");
        check(Pcm4acVehicleData.cleanName(" PCM \"4\"\\\n ").equals("PCM 4"), Pcm4acVehicleData.cleanName(" PCM \"4\"\\\n "));
        check(Pcm4acVehicleData.cleanName("\u4fdd\u65f6\u6377 Cayenne").equals("\u4fdd\u65f6\u6377 Cayenne"), "CJK kept");
        check(Pcm4acVehicleData.cleanName("abcdefghijklmnopqrstuvwxyz0123456789").length() == 32, "length cap");
        String[][] models = {
            {"4", "4", "0", "Cayman"}, {"4", "4", "5", "Cayman GT4"}, {"4", "5", "0", "Boxster"},
            {"4", "6", "0", "Macan"}, {"5", "6", "0", "Cayenne"}, {"5", "6", "3", "Cayenne Turbo"},
            {"5", "4", "0", "Cayenne"}, {"6", "3", "0", "Panamera"}, {"6", "2", "0", "Panamera Sport Turismo"},
            {"6", "4", "0", "911"}, {"6", "5", "0", "911 Cabriolet"}, {"6", "5", "2", "911 Targa"},
            {"6", "4", "3", "911 Turbo"}, {"6", "5", "3", "911 Turbo Cabriolet"}, {"6", "4", "4", "911 GT3"},
            {"6", "4", "5", "911 GT2 RS"}, {"6", "4", "6", "911 GT3 Touring"}, {"6", "4", "7", "911 GT3 RS"},
        };
        for (int i = 0; i < models.length; i++) {
            String got = Pcm4acVehicleData.modelName(Integer.parseInt(models[i][0]), 0,
                Integer.parseInt(models[i][1]), Integer.parseInt(models[i][2]));
            check(models[i][3].equals(got), "model " + models[i][3] + " got " + got);
            check((got + " 1A2B").length() <= Pcm4acVehicleData.NAME_MAX_CHARS, "name length " + got);
        }
        check(Pcm4acVehicleData.surroundAmplifier(19) && Pcm4acVehicleData.surroundAmplifier(23)
            && !Pcm4acVehicleData.surroundAmplifier(17) && !Pcm4acVehicleData.surroundAmplifier(3)
            && !Pcm4acVehicleData.surroundAmplifier(-1), "surround amplifiers");
        check(Pcm4acVehicleData.amplifierName(19).equals("Premium BOSE Porsche")
            && Pcm4acVehicleData.amplifierName(99).equals("unknown"), "amplifier names");
        check(Pcm4acVehicleData.modelName(0, 0, 0, 0) == null && Pcm4acVehicleData.modelName(7, 3, 6, 0) == null
            && Pcm4acVehicleData.modelName(4, 3, 1, 0) == null, "unknown model");

        /* r6: with nothing known the snapshot claims no gear and no range. */
        byte[] empty = Pcm4acVehicleData.forTest().snapshot(1000L);
        check((empty[5] & (Pcm4acVehicleData.VALID_GEAR | Pcm4acVehicleData.VALID_RANGE)) == 0 && empty[8] == 0, "unknown gear/range not sent");

        /* PVD2: header, valid bits, f32 values, high-frequency staleness. */
        Pcm4acVehicleData v = Pcm4acVehicleData.forTest();
        v.put(Pcm4acVehicleData.S_SPEED, 50.5f, 1000L);
        v.put(Pcm4acVehicleData.S_ODOMETER, 12345.5f, 1000L);
        v.putBool(Pcm4acVehicleData.S_FUEL_WARNING, true, 1000L);
        byte[] q = v.encode2(1500L);
        check(q.length == 24 + 4 * Pcm4acVehicleData.SIGNAL_COUNT, "PVD2 length");
        check(q[0] == 'P' && q[3] == '2' && q[4] == 1 && q[5] == Pcm4acVehicleData.SIGNAL_COUNT, "PVD2 header");
        check(le32(q, 8) == 1 && le32(q, 12) == 1500, "PVD2 seq/ms");
        long bits = (le32(q, 16) & 0xffffffffL) | ((long)le32(q, 20) << 32);
        check(bits == (1L | 1L << Pcm4acVehicleData.S_ODOMETER | 1L << Pcm4acVehicleData.S_FUEL_WARNING), "PVD2 bits " + Long.toHexString(bits));
        check(Float.intBitsToFloat(le32(q, 24)) == 50.5f, "PVD2 speed");
        check(Float.intBitsToFloat(le32(q, 24 + 4 * Pcm4acVehicleData.S_ODOMETER)) == 12345.5f, "PVD2 odometer");
        q = v.encode2(2600L);
        bits = (le32(q, 16) & 0xffffffffL) | ((long)le32(q, 20) << 32);
        check((bits & 1L) == 0 && (bits & 1L << Pcm4acVehicleData.S_ODOMETER) != 0, "speed stale, odometer kept");
        check(le32(q, 24) == 0, "stale value zeroed");
        v.clear(Pcm4acVehicleData.S_ODOMETER);
        check((v.validAt(2600L) & 1L << Pcm4acVehicleData.S_ODOMETER) == 0, "clear");

        /* Motion check: a_long = dv/dt and a_lat = v * yaw(rad) give k = 1. */
        for (int i = 0; i < 20; i++) {
            float speed = 10f + i * 0.2f;                         // +2 m/s^2 at 100 ms
            v.motionSample(speed, 2f, (float)(speed * 10.0 * Math.PI / 180.0), 10f, 30f, 10000L + i * 100L);
        }
        String m = v.motionReport();
        check(m != null && Math.abs(field(m, "k_long=") - 1.0) < 0.01 && Math.abs(field(m, "k_lat=") - 1.0) < 0.01
            && m.indexOf("steer_vs_yaw=same") > 0 && m.indexOf("n_long=19") > 0, m);
        check(v.motionReport() != null, "sums kept across minutes");
        motionTests(args.length > 1 ? args[1] : null);
        check(Pcm4acVehicleData.bits(0x8000000000000101L) == 3, "bit count");

        /* Each listener implements every stock method (the adapters are complete). */
        String[] listeners = { "local.pcm4.Pcm4acVehicleData$Kombi", "local.pcm4.Pcm4acVehicleData$General",
                               "local.pcm4.Pcm4acVehicleData$Dynamic", "local.pcm4.Pcm4acVehicleData$Bluetooth",
                               "local.pcm4.Pcm4acVehicleData$Sound" };
        for (int i = 0; i < listeners.length; i++) {
            Class c = Class.forName(listeners[i]);
            check(!Modifier.isAbstract(c.getModifiers()), listeners[i] + " abstract");
            Method[] all = c.getMethods();
            for (int j = 0; j < all.length; j++) {
                check(!Modifier.isAbstract(all[j].getModifiers()), listeners[i] + " lacks " + all[j]);
            }
        }

        JarFile jar = new JarFile(args[0]);
        try {
            byte[] manager = entry(jar, "de/audi/app/terminalmode/osgi/ServiceManagerImpl.class");
            check(manager[7] == 48, "ServiceManagerImpl not Java 1.4");
            check(new String(manager, "ISO-8859-1").indexOf("local/pcm4/Pcm4acVehicleData") >= 0, "start call");
            String[] helpers = { "Pcm4acVehicleData", "Pcm4acVehicleData$Kombi", "Pcm4acVehicleData$General",
                                 "Pcm4acVehicleData$Dynamic", "Pcm4acKombiAdapter", "Pcm4acGeneralAdapter",
                                 "Pcm4acVehicleStatesAdapter", "Pcm4acVehicleData$Bluetooth", "Pcm4acBluetoothAdapter",
                                 "Pcm4acVehicleData$Sound", "Pcm4acSoundAdapter",
                                 "Pcm4acVehicleMotion", "Pcm4acVehicleMotion$Fit" };
            for (int i = 0; i < helpers.length; i++) {
                check(entry(jar, "local/pcm4/" + helpers[i] + ".class")[7] == 48, helpers[i] + " version");
            }
            check(jar.getEntry("de/audi/app/terminalmode/bt/dsi/BTDSIController.class") != null, "A17 hooks kept");
        } finally {
            jar.close();
        }
        System.out.println("Pcm4acVehicleDataTest: ok");
    }
}
