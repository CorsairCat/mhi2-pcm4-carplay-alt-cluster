package local.pcm4;

/**
 * A21: vehicle motion for CarPlay (VehicleGyroData / VehicleAccelerometerData).
 *
 * Integration: DSI's high-frequency record carries longitudinal and lateral
 * acceleration and the yaw rate about 7-8 times a second. Each value is held
 * from its sample until the next one (at most HOLD_MS) and integrated over
 * 200 ms windows aligned to multiples of 200 ms (box integral, time weighted);
 * a window with less than 100 ms of data is dropped. Pcm4acVehicleData writes the
 * new window means about once a second as
 *
 *   /tmp/pcm4-motion.bin = "PVM1" [u8 ver=1][u8 n][u16 flags][u32 seq]
 *                          n x { i32 age_ms, f32 long m/s^2, f32 lat m/s^2, f32 yaw deg/s }
 *
 * (oldest first, LE; flags bit 0 = calibrated), read by hook/vehicle.
 *
 * Calibration: DSI does not name the units, so they are derived while driving.
 * Consecutive records are grouped into intervals of about 1 s without gaps; per
 * interval (trapezoid means):
 *   long: x = (v_end - v_start) / T,  y = mean a_long   -> k_long = y/x
 *         ~ +-1 when a_long is m/s^2, ~ +-0.102 when it is g
 *   lat:  x = mean(v * yaw),          y = mean a_lat
 *         k_lat = y/x, with yaw taken as deg/s (x * pi/180) and as rad/s
 * Each regression goes through the origin (k = sum xy / sum xx). A result is
 * accepted only with at least 30 intervals each, |correlation| >= 0.6, both
 * directions (speeding up/braking, left/right) seen at least 5 times with
 * slopes that agree within a factor of 2, an acceleration scale that k_long
 * names (m/s^2 or g), and exactly one pair (lateral scale m/s^2 or g, yaw
 * deg/s or rad/s) for which k_lat is within 0.7..1.4. Otherwise nothing is
 * written. 0.6.12: the lateral scale is found on its own. The US 0.6.11 drive
 * had k_long 0.79 (m/s^2) and k_lat 0.083 with yaw in deg/s, i.e. lateral in
 * g (x 9.81 = 0.81), as VW's ESP_Querbeschleunigung (0.01 g) in opendbc.
 *
 * Output: long = sign(k_long) * long scale * raw, lat = sign(k_lat) * lat scale * raw,
 * yaw = yaw unit scale * raw (DSI's own sign; the hook may flip any axis).
 * The calibration is handed to the root keeper as /tmp/pcm4-motion-calibration
 * (small text, numbers only, no identifiers), which keeps it in
 * /mnt/persist/pcm4-wireless/motion-calibration and copies it back at boot.
 */
final class Pcm4acVehicleMotion {
    static final String MAGIC = "PVM1";
    static final long WINDOW_MS = 200L, HOLD_MS = 500L, MIN_COVER_MS = 100L, MAX_AGE_MS = 3000L;
    static final long SEGMENT_MS = 1000L, SEGMENT_GAP_MS = 500L;
    static final int KEEP = 10, MIN_SAMPLES = 30, MIN_SIDE = 5;
    static final double G = 9.80665, RAD_TO_DEG = 57.29578, K_MIN = 0.7, K_MAX = 1.4, MIN_R = 0.6;
    static final double MAX_ACC = 3.0 * G, MAX_YAW = 180.0;
    static final double LONG_MIN_V = 3.0, LONG_MIN_X = 0.3, LAT_MIN_V = 5.0, LAT_MIN_X = 1.0;

    /* ---------------- integration ---------------- */

    private long lastAt = -1L, pos, winEnd = -1L, cover;
    private float hL, hA, hY;
    private double sL, sA, sY;
    private final long[] endAt = new long[KEEP];
    private final float[] mL = new float[KEEP], mA = new float[KEEP], mY = new float[KEEP];
    private int queued;
    private int seq;

    /** One DSI high-frequency record (raw DSI units); speedMs < 0 when the speed is not valid. */
    synchronized void sample(long now, float speedMs, float aLong, float aLat, float yaw) {
        if (Float.isNaN(aLong) || Float.isNaN(aLat) || Float.isNaN(yaw)
            || Float.isInfinite(aLong) || Float.isInfinite(aLat) || Float.isInfinite(yaw)) return;
        segment(now, speedMs, aLong, aLat, yaw);
        advance(now);
        if (winEnd < 0L) {
            pos = now;
            winEnd = (now / WINDOW_MS + 1L) * WINDOW_MS;
            sL = sA = sY = 0.0;
            cover = 0L;
        }
        lastAt = now;
        hL = aLong; hA = aLat; hY = yaw;
    }

    /** Integrates the held value up to now and closes the windows that ended. */
    synchronized void advance(long now) {
        if (winEnd < 0L) return;
        if (now < pos) {                   // clock stepped back: start over
            winEnd = -1L;
            queued = 0;
            return;
        }
        long holdEnd = lastAt + HOLD_MS;
        while (true) {
            long segEnd = Math.min(now, winEnd);
            long b = Math.min(segEnd, holdEnd);
            if (b > pos) {
                long d = b - pos;
                sL += hL * (double)d; sA += hA * (double)d; sY += hY * (double)d;
                cover += d;
            }
            pos = segEnd;
            if (segEnd < winEnd) return;
            if (cover >= MIN_COVER_MS) push(winEnd, (float)(sL / cover), (float)(sA / cover), (float)(sY / cover));
            sL = sA = sY = 0.0;
            cover = 0L;
            if (pos >= holdEnd) {           // no data until the next sample
                winEnd = -1L;
                return;
            }
            winEnd += WINDOW_MS;
        }
    }

    private void push(long end, float l, float a, float y) {
        if (queued == KEEP) {
            System.arraycopy(endAt, 1, endAt, 0, KEEP - 1);
            System.arraycopy(mL, 1, mL, 0, KEEP - 1);
            System.arraycopy(mA, 1, mA, 0, KEEP - 1);
            System.arraycopy(mY, 1, mY, 0, KEEP - 1);
            queued--;
        }
        endAt[queued] = end; mL[queued] = l; mA[queued] = a; mY[queued] = y;
        queued++;
    }

    /** Raw window means that ended since the last call: rows of { end ms, long, lat, yaw }. Test hook. */
    synchronized double[][] drainRaw(long now) {
        advance(now);
        double[][] out = new double[queued][];
        for (int i = 0; i < queued; i++) out[i] = new double[] { endAt[i], mL[i], mA[i], mY[i] };
        queued = 0;
        return out;
    }

    static boolean plausible(double l, double a, double y) {
        return !Double.isNaN(l) && !Double.isNaN(a) && !Double.isNaN(y)
            && Math.abs(l) <= MAX_ACC && Math.abs(a) <= MAX_ACC && Math.abs(y) <= MAX_YAW;
    }

    /**
     * The PVM1 file for this write: the windows that ended since the last call,
     * calibrated. Drains the queue either way, so a window is never sent twice.
     * Returns null while not calibrated or when there is no new window.
     */
    synchronized byte[] encode(long now) {
        advance(now);
        if (!calibrated) { queued = 0; return null; }
        double[] l = new double[queued], a = new double[queued], y = new double[queued];
        int[] age = new int[queued];
        int n = 0;
        for (int k = 0; k < queued; k++) {
            if (now < endAt[k] || now - endAt[k] > MAX_AGE_MS) continue;
            double lv = mL[k] * accScale * signLong, av = mA[k] * latScale * signLat, yv = mY[k] * yawScale * signYaw;
            if (!plausible(lv, av, yv)) continue;
            age[n] = (int)(now - endAt[k]); l[n] = lv; a[n] = av; y[n] = yv;
            n++;
        }
        queued = 0;
        if (n == 0) return null;
        byte[] p = new byte[12 + 16 * n];
        for (int i = 0; i < 4; i++) p[i] = (byte)MAGIC.charAt(i);
        p[4] = 1;
        p[5] = (byte)n;
        p[6] = 1;                                  // calibrated
        Pcm4acVehicleData.putInt(p, 8, ++seq);
        for (int i = 0; i < n; i++) {
            int off = 12 + 16 * i;
            Pcm4acVehicleData.putInt(p, off, age[i]);
            Pcm4acVehicleData.putInt(p, off + 4, Float.floatToIntBits((float)l[i]));
            Pcm4acVehicleData.putInt(p, off + 8, Float.floatToIntBits((float)a[i]));
            Pcm4acVehicleData.putInt(p, off + 12, Float.floatToIntBits((float)y[i]));
        }
        return p;
    }

    /* ---------------- calibration intervals ---------------- */

    /** Regression through the origin, with per-direction slopes for the consistency check. */
    static final class Fit {
        int n, nPos, nNeg;
        double xy, xx, yy, xyPos, xxPos, xyNeg, xxNeg;
        void add(double x, double y) {
            n++; xy += x * y; xx += x * x; yy += y * y;
            if (x > 0) { nPos++; xyPos += x * y; xxPos += x * x; }
            else { nNeg++; xyNeg += x * y; xxNeg += x * x; }
        }
        double k() { return xx > 0 ? xy / xx : 0.0; }
        double r() { return xx > 0 && yy > 0 ? xy / Math.sqrt(xx * yy) : 0.0; }
        /** Null when consistent, else why not. */
        String problem() {
            if (n < MIN_SAMPLES) return "n=" + n + " < " + MIN_SAMPLES;
            if (Math.abs(r()) < MIN_R) return "correlation " + (float)r() + " < " + MIN_R;
            if (nPos < MIN_SIDE || nNeg < MIN_SIDE) return "one direction only (" + nPos + "/" + nNeg + ")";
            double a = xyPos / xxPos, b = xyNeg / xxNeg;
            if (a * b <= 0 || Math.abs(a / b) < 0.5 || Math.abs(a / b) > 2.0)
                return "directions disagree (" + (float)a + " vs " + (float)b + ")";
            return null;
        }
        String brief() { return "n=" + n + " k=" + (float)k() + " r=" + (float)r(); }
    }

    final Fit fitLong = new Fit(), fitDeg = new Fit(), fitRad = new Fit();
    private long segAt = -1L, segPrevAt;
    private double segV0, segPrevV, segPrevL, segPrevA, segPrevVY, segMinV, iL, iA, iVY;

    /** Groups records into ~1 s gap-free intervals and feeds the regressions. */
    private void segment(long now, float v, float aLong, float aLat, float yaw) {
        if (v < 0f || Float.isNaN(v)) { segAt = -1L; return; }
        double vy = v * (double)yaw;
        if (segAt < 0L || now <= segPrevAt || now - segPrevAt > SEGMENT_GAP_MS) {
            segAt = segPrevAt = now;
            segV0 = segPrevV = segMinV = v;
            segPrevL = aLong; segPrevA = aLat; segPrevVY = vy;
            iL = iA = iVY = 0.0;
            return;
        }
        double dt = now - segPrevAt;                 // trapezoid: aligned with (v1 - v0) / T
        iL += (segPrevL + aLong) * 0.5 * dt;
        iA += (segPrevA + aLat) * 0.5 * dt;
        iVY += (segPrevVY + vy) * 0.5 * dt;
        segMinV = Math.min(segMinV, v);
        segPrevAt = now; segPrevV = v; segPrevL = aLong; segPrevA = aLat; segPrevVY = vy;
        long t = now - segAt;
        if (t < SEGMENT_MS) return;
        double x = (v - segV0) * 1000.0 / t, y = iL / t;
        if (segMinV > LONG_MIN_V && Math.abs(x) > LONG_MIN_X) fitLong.add(x, y);
        double vyMean = iVY / t, lat = iA / t;
        if (segMinV > LAT_MIN_V) {
            double deg = vyMean * Math.PI / 180.0;
            if (Math.abs(deg) > LAT_MIN_X) fitDeg.add(deg, lat);
            if (Math.abs(vyMean) > LAT_MIN_X) fitRad.add(vyMean, lat);
        }
        segAt = now; segV0 = v; segMinV = v;
        iL = iA = iVY = 0.0;
    }

    /** Test hook: one finished interval. */
    synchronized void addInterval(double dvdt, double aLong, double vYaw, double aLat) {
        if (Math.abs(dvdt) > LONG_MIN_X) fitLong.add(dvdt, aLong);
        double deg = vYaw * Math.PI / 180.0;
        if (Math.abs(deg) > LAT_MIN_X) fitDeg.add(deg, aLat);
        if (Math.abs(vYaw) > LAT_MIN_X) fitRad.add(vYaw, aLat);
    }

    synchronized String progress() {
        return "long " + fitLong.brief() + " lat_deg " + fitDeg.brief() + " lat_rad " + fitRad.brief();
    }

    /* ---------------- calibration ---------------- */

    boolean calibrated;
    /** accScale: longitudinal; latScale: lateral (raw -> m/s^2). */
    double accScale = 1.0, latScale = 1.0, yawScale = 1.0;
    int signLong = 1, signLat = 1, signYaw = 1, nLong, nLat;
    double kLong, kLat;
    String source = "none";
    /** Why the last calibrate() call did not calibrate (for the log). */
    String reason = "no data";

    static boolean near(double k) {
        double a = Math.abs(k);
        return a >= K_MIN && a <= K_MAX;
    }

    /** Derives the factors from this drive's regressions. The fields change only when it returns true. */
    synchronized boolean calibrate() {
        return calibrate(fitLong, fitDeg, fitRad);
    }

    synchronized boolean calibrate(Fit lon, Fit deg, Fit rad) {
        String why = lon.problem();
        if (why != null) { reason = "long " + why; return false; }
        double kl = lon.k(), acc;
        if (near(kl)) acc = 1.0;
        else if (near(kl * G)) acc = G;
        else { reason = "k_long=" + (float)kl + " is neither m/s^2 nor g"; return false; }
        String whyDeg = deg.problem(), whyRad = rad.problem();
        // Each pair (lateral scale, yaw unit) that puts k_lat in 0.7..1.4.
        int matches = 0;
        boolean isDeg = false;
        double latAcc = 1.0;
        double[] scales = { 1.0, G };
        for (int i = 0; i < scales.length; i++) {
            if (whyDeg == null && near(scales[i] * deg.k())) { matches++; isDeg = true; latAcc = scales[i]; }
            if (whyRad == null && near(scales[i] * rad.k())) { matches++; isDeg = false; latAcc = scales[i]; }
        }
        if (matches != 1) {
            reason = matches > 1 ? "yaw unit ambiguous"
                : "lat matches neither deg/s (" + (whyDeg != null ? whyDeg : "k=" + (float)deg.k())
                  + ") nor rad/s (" + (whyRad != null ? whyRad : "k=" + (float)rad.k()) + ") in m/s^2 or g";
            return false;
        }
        Fit lat = isDeg ? deg : rad;
        accScale = acc;
        latScale = latAcc;
        yawScale = isDeg ? 1.0 : RAD_TO_DEG;
        signLong = kl < 0 ? -1 : 1;
        signLat = lat.k() < 0 ? -1 : 1;
        signYaw = 1;
        nLong = lon.n;
        kLong = kl;
        nLat = lat.n;
        kLat = lat.k();
        calibrated = true;
        source = "drive";
        reason = "";
        return true;
    }

    /** The factors only (what decides the output). */
    synchronized String factors() {
        return "long_scale=" + (float)accScale + " long_sign=" + signLong + " lat_scale=" + (float)latScale
            + " lat_sign=" + signLat + " yaw_scale=" + (float)yawScale + " yaw_sign=" + signYaw;
    }

    synchronized String describe() {
        if (!calibrated) return "motion calibration: state=uncalibrated (" + reason + ")";
        return "motion calibration: state=calibrated source=" + source + " " + factors() + " n_long=" + nLong
            + " k_long=" + (float)kLong + " n_lat=" + nLat + " k_lat=" + (float)kLat;
    }

    /** The persisted text (contract format), numbers only. */
    synchronized String format() {
        return "motion-calibration 1\n"
            + "long_scale=" + (float)accScale + " long_sign=" + signLong + "\n"
            + "lat_scale=" + (float)latScale + " lat_sign=" + signLat + "\n"
            + "yaw_scale=" + (float)yawScale + " yaw_sign=" + signYaw + "\n"
            + "n_long=" + nLong + " n_lat=" + nLat + "\n"
            + "k_long=" + (float)kLong + " k_lat=" + (float)kLat + "\n";
    }

    private static int sign(String v) {
        if ("1".equals(v) || "+1".equals(v)) return 1;
        if ("-1".equals(v)) return -1;
        return 0;
    }

    /** Loads a persisted calibration; anything unexpected leaves the state unchanged. */
    synchronized boolean load(String text, String from) {
        if (text == null || text.length() > 512) return false;
        String t = text.trim();
        if (!t.startsWith("motion-calibration 1")) return false;
        double ls = Double.NaN, as = Double.NaN, ys = Double.NaN, kl = 0.0, kt = 0.0;
        int sl = 0, sa = 0, sy = 0, nl = -1, nt = -1;
        java.util.StringTokenizer tok = new java.util.StringTokenizer(t.substring(20), " \t\r\n");
        try {
            while (tok.hasMoreTokens()) {
                String w = tok.nextToken();
                int eq = w.indexOf('=');
                if (eq <= 0) return false;
                String key = w.substring(0, eq), value = w.substring(eq + 1);
                if (key.equals("long_scale")) ls = Double.parseDouble(value);
                else if (key.equals("lat_scale")) as = Double.parseDouble(value);
                else if (key.equals("yaw_scale")) ys = Double.parseDouble(value);
                else if (key.equals("long_sign")) sl = sign(value);
                else if (key.equals("lat_sign")) sa = sign(value);
                else if (key.equals("yaw_sign")) sy = sign(value);
                else if (key.equals("n_long")) nl = Integer.parseInt(value);
                else if (key.equals("n_lat")) nt = Integer.parseInt(value);
                else if (key.equals("k_long")) kl = Double.parseDouble(value);
                else if (key.equals("k_lat")) kt = Double.parseDouble(value);
                // Unknown keys: a later version's extra; ignored.
            }
        } catch (NumberFormatException e) {
            return false;
        }
        if (sl == 0 || sa == 0 || sy == 0 || nl < MIN_SAMPLES || nt < MIN_SAMPLES) return false;
        double acc;
        if (Math.abs(ls - 1.0) < 1e-3) acc = 1.0;
        else if (Math.abs(ls - G) < 1e-3) acc = G;
        else return false;
        double latAcc;                                        // 0.6.12: lateral unit on its own
        if (Math.abs(as - 1.0) < 1e-3) latAcc = 1.0;
        else if (Math.abs(as - G) < 1e-3) latAcc = G;
        else return false;
        double yaw;
        if (Math.abs(ys - 1.0) < 1e-3) yaw = 1.0;
        else if (Math.abs(ys - RAD_TO_DEG) < 1e-2) yaw = RAD_TO_DEG;
        else return false;
        accScale = acc;
        latScale = latAcc;
        yawScale = yaw;
        signLong = sl;
        signLat = sa;
        signYaw = sy;
        nLong = nl;
        nLat = nt;
        kLong = kl;
        kLat = kt;
        calibrated = true;
        source = from;
        reason = "";
        return true;
    }

    /** The motion switch from /tmp/pcm4-flags-state ("motion=0|1"); on when absent or unreadable. */
    static boolean motionEnabled(String flagsState) {
        if (flagsState == null) return true;
        boolean on = true;
        int start = 0;
        while (start < flagsState.length()) {
            int end = flagsState.indexOf('\n', start);
            if (end < 0) end = flagsState.length();
            String line = flagsState.substring(start, end).trim();
            start = end + 1;
            if (line.equals("motion=0")) on = false;
            else if (line.equals("motion=1")) on = true;
        }
        return on;
    }
}
