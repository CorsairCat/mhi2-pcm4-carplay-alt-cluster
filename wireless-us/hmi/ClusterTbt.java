package local.pcm4;

import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.InterruptedIOException;
import java.net.InetAddress;
import java.net.ServerSocket;
import java.net.Socket;

import de.audi.atip.interapp.combi.bap.navi.CombiBAPServiceNavi;
import de.audi.atip.interapp.combi.bap.navi.data.CombiBAPNaviLaneGuidanceData;
import de.audi.atip.interapp.combi.bap.navi.data.CombiBAPNaviManeuverDescriptor;
import de.audi.tghu.navi.app.cluster.BAPDistanceFormatter;
import de.audi.tghu.navi.app.cluster.CombiBAPListener;

/**
 * A21 r4 wireless turn-by-turn on the cluster's native navigation page
 * (docs/REGION_PORTING.md, "Cluster turn-by-turn").
 *
 * The wireless hook (libcarplay_hook.so in dio_manager) decodes the iPhone's
 * iAP2 route guidance (0x5201/0x5202/0x5204) and publishes it as
 * EVT_RGD_UPDATE text frames on its bus: the hook connects, as a client, to
 * TCP 127.0.0.1:19810, sends HELLO and its sticky snapshot, then live frames.
 * This class is that server. It never sends anything, so no other hook
 * module sees a command. One daemon thread reads; frames other than
 * EVT_RGD_UPDATE are read and discarded.
 *
 * PatchClusterTbt makes the stock CombiBAPListener.setCombiService(svc) call
 * wrap(this, svc, bapDistanceFormatter) first: the listener then talks to a
 * TbtGate. Decoded routes are mapped by TbtMapper and written to the cluster
 * only on the factory navigation dispatcher thread
 * (Navigation.getInstance().getDispatcher().execute(Runnable)), the thread
 * the stock listener writes on. The reader only hands the latest state over
 * (coalesced, never blocking), so neither the OEM callbacks nor the hook
 * ever wait on the socket.
 *
 * Ownership: an active iPhone route (route_state != 0) owns the route
 * guidance functions; the gate drops the stock writes to them. Route end
 * (route_state 0: arrival, cancel, phone disconnect, new identification,
 * hook shutdown), socket close or the switch going off releases them: the
 * stock setCombiService is called again with the same gate, so the stock
 * updateAll() repaints the stock state; when it writes no RGStatus,
 * clearRoute writes the stock route-end set. Each connection is an epoch; a
 * state of an older epoch is never applied.
 *
 * Distances: the stock BAPDistanceFormatter of this listener, with the stock
 * metric test (Distance.getSystemUnit() == 1), exactly as the stock
 * updateDistanceToNextManeuver/updateDistanceToDestination. Time: remaining
 * seconds, TimeToDestination type 0 (time to destination), the stock unit
 * rule (DateMetric.timeFormat == 10 ? 0 : 1).
 *
 * Switch "Turn-by-turn in cluster": key tbt in /tmp/pcm4-flags-state,
 * default on. Off: socket closed, ownership released.
 *
 * Log /tmp/pcm4-rgd.log (bounded): numbers and enums only; street names as
 * their length. No position, names, identifiers.
 */
public final class ClusterTbt implements Runnable {
    interface Dispatch { boolean post(Runnable job); }
    interface Units {
        int[] turn(int meters);
        int[] destination(int meters);
        int timeUnit();
    }

    static final int PORT = 19810;
    static final int MAGIC = 0x43504842;
    static final int EVT_RGD_UPDATE = 0x0020;
    static final int MAX_PAYLOAD = 128 * 1024;
    static final long LOG_MAX = 32768;
    static String statePath = "/tmp/pcm4-flags-state";
    static String logPath = "/tmp/pcm4-rgd.log";
    static int port = PORT;
    static int timeoutMs = 2000;
    /** Tests: replaces the navigation dispatcher. */
    static Dispatch dispatch;
    static volatile boolean stop;

    private static final Object LOCK = new Object();
    private static Thread reader;
    private static TbtGate gate;
    private static CombiBAPListener listener;
    private static Units units;
    private static TbtOutput latest;
    private static int latestEpoch, epoch;
    private static boolean posted;
    private static String last;
    private static final String[] sent = new String[9];
    static int frames, others, applied, owns, releases;

    private static final Runnable APPLY = new ClusterTbt();

    private ClusterTbt() { }

    /* ---------------- stock entry ---------------- */

    /** Called first in the stock CombiBAPListener.setCombiService(svc). Never throws. */
    public static CombiBAPServiceNavi wrap(CombiBAPListener owner, CombiBAPServiceNavi svc, BAPDistanceFormatter f) {
        try {
            if (svc instanceof TbtGate) return svc;          // the release replay below
            if (svc == null) {
                synchronized (LOCK) { gate = null; }
                log("service removed");
                return null;
            }
            Units u = f == null ? null : new StockUnits(f);
            return install(owner, svc, u);
        } catch (Throwable t) {
            log("wrap failed " + t.getClass().getName());
            return svc;
        }
    }

    static CombiBAPServiceNavi install(CombiBAPListener owner, CombiBAPServiceNavi svc, Units u) {
        TbtGate g = new TbtGate(svc);
        boolean again;
        synchronized (LOCK) {
            gate = g;
            listener = owner;
            units = u;
            clearSent();
            again = latest != null && latest.active;
        }
        log("service wrapped units=" + (u == null ? 0 : 1));
        start();
        if (again) repost();
        return g;
    }

    static synchronized void start() {
        if (reader != null || stop) return;
        Thread t = new Thread(new Reader(), "pcm4-tbt");
        t.setDaemon(true);
        reader = t;
        t.start();
    }

    /* ---------------- switch ---------------- */

    /** Key tbt in the keeper's state; absent or unreadable = on. */
    static boolean enabled() {
        String text = ClusterZoom.read(statePath, 256);
        if (text == null) return true;
        int start = 0;
        boolean on = true;
        while (start < text.length()) {
            int end = text.indexOf('\n', start);
            if (end < 0) end = text.length();
            String line = text.substring(start, end).trim();
            start = end + 1;
            if (line.equals("tbt=0")) on = false;
            else if (line.equals("tbt=1")) on = true;
        }
        return on;
    }

    /* ---------------- reader thread → dispatcher ---------------- */

    static int nextEpoch() {
        synchronized (LOCK) { return ++epoch; }
    }

    /** Hands the newest state over; at most one dispatcher job is pending. */
    static void submit(TbtOutput o, int ep) {
        synchronized (LOCK) {
            latest = o;
            latestEpoch = ep;
            if (posted) return;
            posted = true;
        }
        post();
    }

    static void release(String reason, int ep) {
        TbtOutput o = new TbtOutput();
        o.reason = reason;
        submit(o, ep);
    }

    private static void repost() {
        synchronized (LOCK) {
            if (posted) return;
            posted = true;
        }
        post();
    }

    private static void post() {
        boolean ok;
        try {
            Dispatch d = dispatch;
            if (d != null) ok = d.post(APPLY);
            else {
                de.audi.tghu.navi.app.Navigation nav = de.audi.tghu.navi.app.Navigation.getInstance();
                ok = nav != null && nav.getDispatcher() != null && nav.getDispatcher().execute(APPLY) != null;
            }
        } catch (Throwable t) {
            ok = false;
        }
        if (!ok) {
            synchronized (LOCK) { posted = false; }
            log("dispatcher unavailable; state kept for the next frame");
        }
    }

    /** On the navigation dispatcher. */
    public void run() {
        apply();
    }

    static void apply() {
        TbtOutput o;
        TbtGate g;
        Units u;
        int ep, now;
        synchronized (LOCK) {
            o = latest;
            ep = latestEpoch;
            now = epoch;
            posted = false;
            g = gate;
            u = units;
        }
        if (o == null || g == null) return;
        if (ep != now && o.active) return;              // an older connection's route is never shown
        boolean on = enabled();
        try {
            if (o.active && on) {
                if (!g.owned()) {
                    g.own();
                    clearSent();
                    owns++;
                    log("own epoch=" + ep + " gen=" + digits(o.generation));
                }
                write(g, o, u);
                applied++;
                String shape = o.shape();
                if (!shape.equals(last)) {               // 0.8.0: not on distance/time alone
                    last = shape;
                    log("tbt " + o.describe());
                }
            } else if (g.owned()) {
                releaseGate(g, !on ? "switch-off" : o.reason != null ? o.reason : "route-end:" + o.routeState);
            }
        } catch (Throwable t) {
            log("apply failed " + t.getClass().getName());
        }
    }

    private static void releaseGate(TbtGate g, String reason) {
        int dropped = g.dropped;
        g.release();
        clearSent();
        last = null;
        CombiBAPListener l;
        synchronized (LOCK) { l = listener; }
        boolean replay = false;
        try {
            if (l != null) { l.setCombiService(g); replay = true; }
        } catch (Throwable t) {
            log("stock replay failed " + t.getClass().getName());
        }
        boolean rg = g.rgSeen();
        if (!rg) {
            try { clearRoute(g, units()); } catch (Throwable ignored) { }
        }
        releases++;
        log("release reason=" + reason + " stock_dropped=" + dropped + " stock_replay=" + (replay ? 1 : 0)
            + " stock_rgstatus=" + (rg ? 1 : 0));
    }

    private static void clearSent() {
        for (int i = 0; i < sent.length; i++) sent[i] = null;
    }

    private static boolean changed(int slot, String key) {
        if (key.equals(sent[slot])) return false;
        sent[slot] = key;
        return true;
    }

    /**
     * The stock route end when the stock replay wrote no RGStatus (stock
     * CombiBAPListener.updateRGStatusAndType with rgStatus 0): RGStatus 0,
     * ActiveRGType, then TurnToInfo "", DistanceToDestination invalid,
     * TimeToDestination type 15, LaneGuidance off, DistanceToNextManeuver
     * invalid, an empty ManeuverDescriptor, ExitView.
     */
    static void clearRoute(TbtGate g, Units u) {
        g.phoneRGStatus(0);
        g.repeatActiveRGType();
        g.phoneTurnTo("");
        int[] dest = u == null ? new int[] { -1, 0 } : u.destination(-1);
        g.phoneDistanceToDestination(dest[0], dest[1]);
        g.phoneTimeToDestination(15, u == null ? 1 : u.timeUnit(), -1);
        g.phoneLanes(false, new CombiBAPNaviLaneGuidanceData[0]);
        int[] turn = u == null ? new int[] { -1, 0 } : u.turn(-1);
        g.phoneDistanceToNextManeuver(turn[0], turn[1]);
        g.phoneManeuvers(new CombiBAPNaviManeuverDescriptor[0]);
        g.repeatExitView();
    }

    private static Units units() {
        synchronized (LOCK) { return units; }
    }

    /**
     * Phone values, BAP NavSD order: RGStatus, ManeuverDescriptor, distances, lanes, state, texts, time.
     * 0.7.21, as the stock CombiBAPListener: RGStatus 1 is followed by ActiveRGType, and every
     * ManeuverDescriptor (and the route start) by DistanceToNextManeuver and ExitView, even when
     * those values did not change, so the stock BAP function sync each change opens completes
     * at once instead of after its 20 s timeout.
     */
    static void write(TbtGate g, TbtOutput o, Units u) {
        boolean start = changed(0, "1");
        if (start) {
            g.phoneRGStatus(1);
            g.repeatActiveRGType();
        }
        StringBuffer k = new StringBuffer();
        CombiBAPNaviManeuverDescriptor[] d = new CombiBAPNaviManeuverDescriptor[o.main.length];
        for (int i = 0; i < d.length; i++) {
            d[i] = new CombiBAPNaviManeuverDescriptor(o.main[i], o.direction[i], 0, new byte[0]);
            k.append(o.main[i]).append('/').append(o.direction[i]).append(',');
        }
        boolean maneuver = changed(1, k.toString());
        if (maneuver) g.phoneManeuvers(d);
        int[] turn = u == null ? new int[] { -1, 0 } : u.turn(o.maneuverMeters);
        if (changed(2, turn[0] + "/" + turn[1]) || maneuver || start) g.phoneDistanceToNextManeuver(turn[0], turn[1]);
        if (maneuver || start) g.repeatExitView();
        k = new StringBuffer();
        CombiBAPNaviLaneGuidanceData[] lanes = new CombiBAPNaviLaneGuidanceData[o.lanesShown ? o.laneCount : 0];
        for (int i = 0; i < lanes.length; i++) {
            lanes[i] = new CombiBAPNaviLaneGuidanceData(o.lanePosition[i], o.laneDirection[i], o.laneSide[i], (short) 0,
                (byte) 0, (byte) 0, (byte) 0, o.laneInfo[i]);
            k.append(o.lanePosition[i]).append('/').append(o.laneDirection[i]).append('/').append(o.laneInfo[i]);
            for (int j = 0; j < o.laneSide[i].length; j++) k.append('.').append(o.laneSide[i][j]);
            k.append(',');
        }
        if (changed(3, (o.lanesShown ? "1:" : "0:") + k)) g.phoneLanes(o.lanesShown, lanes);
        if (changed(4, String.valueOf(o.maneuverState))) g.phoneManeuverState(o.maneuverState);
        String road = o.road == null ? "" : o.road;
        if (changed(5, road)) g.phoneCurrentPosition(road);
        if (changed(6, o.turnTo)) g.phoneTurnTo(o.turnTo);
        int[] dest = u == null ? new int[] { -1, 0 } : u.destination(o.destinationMeters);
        if (changed(7, dest[0] + "/" + dest[1])) g.phoneDistanceToDestination(dest[0], dest[1]);
        int unit = u == null ? 1 : u.timeUnit();
        String t = o.remainingSeconds < 0 ? "15/" + unit : "0/" + unit + "/" + o.remainingSeconds;
        if (changed(8, t)) {
            if (o.remainingSeconds < 0) g.phoneTimeToDestination(15, unit, -1);
            else g.phoneTimeToDestination(0, unit, o.remainingSeconds);
        }
    }

    /* ---------------- socket ---------------- */

    /* The listening socket while serving, and a newer connection that replaced the served one. Reader thread only. */
    static ServerSocket listening;
    static Socket pending;
    /* The served link carries an active route: a newer link waits until it ends
     * (r5: the wired mm-ipod feeder and the wireless hook may both connect). */
    static volatile boolean servedActive;

    static final class Reader implements Runnable {
        public void run() {
            log("reader started port=" + port);
            ServerSocket server = null;
            boolean wasOn = true;
            long bindLogged = 0;
            while (!stop) {
                boolean on = enabled();
                boolean turnedOff = wasOn && !on;
                if (on != wasOn) {
                    log("switch tbt=" + (on ? 1 : 0));
                    wasOn = on;
                }
                if (!on) {
                    server = close(server);
                    if (turnedOff) release("switch-off", currentEpoch());
                    sleep(2000);
                    continue;
                }
                if (server == null) {
                    try {
                        server = new ServerSocket(port, 1, InetAddress.getByName("127.0.0.1"));
                        server.setSoTimeout(timeoutMs);
                        log("listening 127.0.0.1:" + port);
                    } catch (Throwable t) {
                        server = close(server);
                        long now = System.currentTimeMillis();
                        if (now - bindLogged > 60000) {
                            bindLogged = now;
                            log("bind failed " + t.getClass().getName() + "; retrying");
                        }
                        sleep(5000);
                        continue;
                    }
                }
                Socket s = pending;
                pending = null;
                if (s == null) try {
                    s = server.accept();
                } catch (InterruptedIOException idle) {
                    continue;
                } catch (Throwable t) {
                    log("accept failed " + t.getClass().getName());
                    server = close(server);
                    sleep(1000);
                    continue;
                }
                listening = server;
                serve(s);
                listening = null;
            }
            if (pending != null) try { pending.close(); } catch (Throwable ignored) { }
            close(server);
        }
    }

    static int currentEpoch() {
        synchronized (LOCK) { return epoch; }
    }

    static void serve(Socket s) {
        int ep = nextEpoch();
        TbtRoute route = new TbtRoute();
        String why = "disconnect";
        int n = 0;
        servedActive = false;
        log("connected epoch=" + ep);
        try {
            s.setSoTimeout(timeoutMs);
            InputStream in = s.getInputStream();
            byte[] head = new byte[16];
            byte[] buf = new byte[4096];
            while (!stop) {
                int r = readFully(in, head, 16);
                if (r != 0) { why = r < 0 ? "disconnect" : r == 2 ? "replaced" : "switch-off"; break; }
                if (u32(head, 0) != MAGIC) { why = "bad-magic"; break; }
                int type = ((head[8] & 255) << 8) | (head[9] & 255);
                long len = u32(head, 12) & 0xFFFFFFFFL;
                if (len > MAX_PAYLOAD) { why = "oversize"; break; }
                if (type != EVT_RGD_UPDATE) {
                    others++;
                    r = skip(in, (int) len);
                    if (r != 0) { why = r < 0 ? "disconnect" : "switch-off"; break; }
                    continue;
                }
                if (buf.length < len) buf = new byte[(int) len];
                r = readFully(in, buf, (int) len);
                if (r != 0) { why = r < 0 ? "truncated" : "switch-off"; break; }
                frames++;
                n++;
                int bad = route.malformed;
                if (!route.apply(buf, (int) len)) { log("frame rejected len=" + len); continue; }
                if (route.malformed != bad) log("frame malformed_lines=" + (route.malformed - bad) + " len=" + len);
                TbtOutput o = TbtMapper.compute(route, System.currentTimeMillis() / 1000L);
                if (!o.active) o.reason = reason(route.text("disconnect_reason"), o.routeState);
                submit(o, ep);
                servedActive = o.active;
            }
        } catch (Throwable t) {
            why = "error " + t.getClass().getName();
        } finally {
            servedActive = false;
            try { s.close(); } catch (Throwable ignored) { }
        }
        log("closed epoch=" + ep + " frames=" + n + " reason=" + why);
        release(why.startsWith("switch") ? "switch-off" : "disconnect", ep);
    }

    /** disconnect_reason is a hook enum (init, new_identify, shutdown, ...); anything else is not logged. */
    static String reason(String hook, int state) {
        if (hook != null && hook.length() > 0 && hook.length() <= 24) {
            boolean ok = true;
            for (int i = 0; i < hook.length(); i++) {
                char c = hook.charAt(i);
                if (!((c >= 'a' && c <= 'z') || c == '_')) ok = false;
            }
            if (ok) return "route-end:" + hook;
        }
        return "route-end:" + state;
    }

    private static String digits(String s) {
        if (s == null) return "-";
        for (int i = 0; i < s.length(); i++) if (s.charAt(i) < '0' || s.charAt(i) > '9') return "?";
        return s.length() > 20 ? "?" : s;
    }

    static int u32(byte[] b, int o) {
        return ((b[o] & 255) << 24) | ((b[o + 1] & 255) << 16) | ((b[o + 2] & 255) << 8) | (b[o + 3] & 255);
    }

    /**
     * 0 = read, -1 = end of stream, 1 = switch went off while waiting, 2 = a newer
     * connection is waiting (the hook reconnected; the newest one wins, as in the
     * hook's own Java server). Checked only while the served link is idle and
     * has no active route.
     */
    static int readFully(InputStream in, byte[] b, int len) throws java.io.IOException {
        int off = 0;
        while (off < len) {
            int r;
            try {
                r = in.read(b, off, len - off);
            } catch (InterruptedIOException idle) {
                if (stop || !enabled()) return 1;
                if (!servedActive && newer()) return 2;
                continue;
            }
            if (r < 0) return -1;
            off += r;
        }
        return 0;
    }

    private static boolean newer() {
        ServerSocket server = listening;
        if (server == null || pending != null) return pending != null;
        try {
            server.setSoTimeout(1);
            pending = server.accept();
            return true;
        } catch (Throwable none) {
            return false;
        } finally {
            try { server.setSoTimeout(timeoutMs); } catch (Throwable ignored) { }
        }
    }

    static int skip(InputStream in, int len) throws java.io.IOException {
        byte[] b = new byte[len < 4096 ? len : 4096];
        while (len > 0) {
            int r = readFully(in, b, len < b.length ? len : b.length);
            if (r != 0) return r;
            len -= len < b.length ? len : b.length;
        }
        return 0;
    }

    private static ServerSocket close(ServerSocket s) {
        if (s != null) try { s.close(); } catch (Throwable ignored) { }
        return null;
    }

    private static void sleep(long ms) {
        try { Thread.sleep(ms); } catch (InterruptedException ignored) { }
    }

    /* ---------------- log ---------------- */

    static synchronized void log(String what) {
        FileOutputStream out = null;
        try {
            File file = new File(logPath);
            boolean append = file.length() < LOG_MAX;
            String line = (append ? "" : "PCM4RGDLOG1 restarted at " + LOG_MAX + " bytes\n")
                + System.currentTimeMillis() + " " + what + "\n";
            out = new FileOutputStream(file, append);
            out.write(line.getBytes("US-ASCII"));
        } catch (Throwable ignored) {
        } finally {
            if (out != null) try { out.close(); } catch (Throwable ignored) { }
        }
    }

    /* ---------------- stock units ---------------- */

    static final class StockUnits implements Units {
        private final BAPDistanceFormatter f;

        StockUnits(BAPDistanceFormatter f) { this.f = f; }

        private static boolean metric() { return de.audi.atip.metrics.Distance.getSystemUnit() == 1; }

        public int[] turn(int meters) {
            BAPDistanceFormatter.BAPDistance d = f.formatDistanceToTurn(meters, metric());
            return new int[] { d.getValue(), d.getUnit() };
        }

        public int[] destination(int meters) {
            BAPDistanceFormatter.BAPDistance d = f.formatDistanceToDestination(meters, metric());
            return new int[] { d.getValue(), d.getUnit() };
        }

        public int timeUnit() { return de.audi.atip.metrics.DateMetric.timeFormat == 10 ? 0 : 1; }
    }
}
