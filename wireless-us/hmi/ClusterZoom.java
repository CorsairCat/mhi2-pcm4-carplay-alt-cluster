package local.pcm4;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;

/**
 * A21 r3 cluster map zoom (docs/REGION_PORTING.md).
 *
 * The patched stock CombiBAPListener.setMapScale(int steps) (BAP NavSD
 * MapScale_SetGet from the cluster: right roller, map menu, Auto zoom off,
 * Man. zoom, turn) calls scale() first. True means the steps went to CarPlay:
 * the caller then sends the stock MapScale_Status reply (its own
 * updateMapScale(), scale unchanged) and returns. False means the stock method
 * runs unchanged, reply included. scale() never throws.
 *
 * Steps are taken only while CarPlay owns the cluster map page
 * (ProjectionBridge.pcm4ClusterOwned(), injected by PatchClusterZoom) and the
 * "Cluster map zoom" switch (key zoom in /tmp/pcm4-flags-state, default on)
 * is on. They are handed to the native hook as one record in
 * /tmp/pcm4-cluster-zoom (native/pcm4_zoom.h); the hook sends
 * changeMapZoomLevel to the cluster display of the live session only.
 *
 * Every request is logged in /tmp/pcm4-cluster-zoom.log (bounded): steps,
 * auto-zoom state, scale, gate, consumed or not and the result. Numbers only.
 */
public final class ClusterZoom {
    static final int MAX_STEP = 8;
    static final long LOG_MAX = 32768;
    static final long EPOCH = System.currentTimeMillis();
    static String statePath = "/tmp/pcm4-flags-state";
    static String requestPath = "/tmp/pcm4-cluster-zoom";
    static String logPath = "/tmp/pcm4-cluster-zoom.log";
    /** Tests only: -1 asks ProjectionBridge, 0/1 forces the cluster owner. */
    static int testOwned = -1;
    private static long seq, total;

    private ClusterZoom() { }

    static int clamp(int steps) {
        return steps > MAX_STEP ? MAX_STEP : steps < -MAX_STEP ? -MAX_STEP : steps;
    }

    /** The switch: key zoom in the keeper's state file; absent or unreadable = on. */
    static boolean enabled() {
        String text = read(statePath, 256);
        if (text == null) return true;
        int start = 0;
        boolean on = true;
        while (start < text.length()) {
            int end = text.indexOf('\n', start);
            if (end < 0) end = text.length();
            String line = text.substring(start, end).trim();
            start = end + 1;
            if (line.equals("zoom=0")) on = false;
            else if (line.equals("zoom=1")) on = true;
        }
        return on;
    }

    static boolean owned() {
        if (testOwned >= 0) return testOwned == 1;
        return ProjectionBridge.pcm4ClusterOwned();
    }

    public static boolean scale(int steps, int autoZoom, boolean autoZoomActive, int scale) {
        try {
            boolean on = enabled();
            boolean owner = on && steps != 0 && owned();
            int step = clamp(steps);
            boolean consumed = false;
            String result;
            if (!on) result = "switch-off";
            else if (steps == 0) result = "no-step";
            else if (!owner) result = "not-on-cluster";
            else if (send(step)) { consumed = true; result = "sent"; }
            else result = "write-failed";
            log(steps, step, autoZoom, autoZoomActive, scale, on, owner, consumed, result);
            return consumed;
        } catch (Throwable ignored) {
            return false;
        }
    }

    /** One cumulative record (native/pcm4_zoom.h); rolled back if it cannot be written. */
    static synchronized boolean send(int step) {
        long nextSeq = seq + 1, nextTotal = total + step;
        String record = "PCM4ZOOM1\n" + EPOCH + " " + nextSeq + " " + nextTotal + " " + step + "\nEND1\n";
        try {
            replace(requestPath, record);
        } catch (Throwable failed) {
            return false;
        }
        seq = nextSeq;
        total = nextTotal;
        return true;
    }

    static synchronized long sequence() { return seq; }

    private static void log(int steps, int step, int autoZoom, boolean active, int scale, boolean on,
                            boolean owner, boolean consumed, String result) {
        FileOutputStream out = null;
        try {
            File file = new File(logPath);
            boolean append = file.length() < LOG_MAX;
            String line = (append ? "" : "PCM4ZOOMLOG1 restarted at " + LOG_MAX + " bytes\n")
                + System.currentTimeMillis() + " steps=" + steps + " step=" + step + " autozoom=" + autoZoom
                + " autozoom_active=" + (active ? 1 : 0) + " scale_old=" + scale
                + " scale_new=" + (consumed ? String.valueOf(scale) : "stock") + " switch=" + (on ? 1 : 0)
                + " cluster=" + (owner ? 1 : 0) + " consumed=" + (consumed ? 1 : 0) + " result=" + result
                + " seq=" + sequence() + "\n";
            out = new FileOutputStream(file, append);
            out.write(line.getBytes("US-ASCII"));
        } catch (Throwable ignored) {
        } finally {
            if (out != null) try { out.close(); } catch (Throwable ignored) { }
        }
    }

    static String read(String path, int max) {
        FileInputStream in = null;
        try {
            in = new FileInputStream(path);
            byte[] data = new byte[max];
            int count = 0, n;
            while (count < max && (n = in.read(data, count, max - count)) > 0) count += n;
            return new String(data, 0, count, "US-ASCII");
        } catch (Throwable absent) {
            return null;
        } finally {
            if (in != null) try { in.close(); } catch (Throwable ignored) { }
        }
    }

    private static void write(String path, String value) throws IOException {
        FileOutputStream out = new FileOutputStream(path, false);
        try { out.write(value.getBytes("US-ASCII")); } finally { out.close(); }
    }

    /** Write .new, then rename; File.renameTo has failed on the unit (A18), so fall back to one in-place write. */
    static void replace(String path, String value) throws IOException {
        File tmp = new File(path + ".new"), out = new File(path);
        write(tmp.getPath(), value);
        if (tmp.renameTo(out)) return;
        out.delete();
        if (tmp.renameTo(out)) return;
        tmp.delete();
        write(path, value);
    }
}
