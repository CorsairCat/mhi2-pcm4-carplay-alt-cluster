package local.pcm4;

import java.io.File;
import java.io.OutputStream;
import java.lang.reflect.Field;
import java.lang.reflect.InvocationHandler;
import java.lang.reflect.Method;
import java.lang.reflect.Proxy;
import java.net.Socket;
import java.util.ArrayList;
import java.util.List;

import de.audi.atip.interapp.combi.bap.navi.CombiBAPServiceNavi;
import de.audi.atip.interapp.combi.bap.navi.data.CombiBAPNaviLaneGuidanceData;
import de.audi.atip.interapp.combi.bap.navi.data.CombiBAPNaviManeuverDescriptor;

/**
 * A21 r4 cluster turn-by-turn, run against the patched add-on and the
 * region's stock.jar (build-region-hmi.sh):
 *   java -cp tests:OUT.jar:stock.jar local.pcm4.ClusterTbtTest
 *
 * Synthetic EVT_RGD_UPDATE frames in the hook's text format (rgd_hook.c):
 * truncated and malformed frames, future maneuver types, route end,
 * reconnect (epochs), phone change (new route_generation, new_identify),
 * unit conversion through the stock BAPDistanceFormatter, lanes, the switch,
 * the ownership gate and its stock replay through the patched
 * CombiBAPListener.setCombiService, and the bounded log.
 */
public final class ClusterTbtTest {
    static final String COMBI = "de.audi.tghu.navi.app.cluster.CombiBAPListener";
    static final List calls = new ArrayList();

    static void check(boolean ok, String what) {
        if (!ok) throw new AssertionError(what);
    }

    static byte[] frame(String text) throws Exception {
        return text.getBytes("UTF-8");
    }

    static TbtRoute route(String text) throws Exception {
        TbtRoute r = new TbtRoute();
        byte[] b = frame(text);
        check(r.apply(b, b.length), "frame accepted");
        return r;
    }

    static void apply(TbtRoute r, String text) throws Exception {
        byte[] b = frame(text);
        check(r.apply(b, b.length), "frame accepted");
    }

    static final String ACTIVE = "@routeguidance\nroute_generation:n:7\nroute_state:n:1\nmaneuver_state:n:2\n"
        + "dist_dest_m:n:12500\ndist_maneuver_m:n:350\neta_seconds:n:1800000000\ntime_remaining_seconds:n:1500\n"
        + "current_road:s:Secret Road\ndestination:s:Hidden Place\nsource_name:s:Maps\n"
        + "lane_guidance_index:n:4\nlane_guidance_total:n:9\nlane_guidance_showing:n:1\nmaneuver_count:n:3\n"
        + "maneuver_list:s:2,5,9\n"
        + "m2_full:n:1\nm2_type:n:1\nm2_turn_angle:n:-90\nm2_exit_angle:n:-90\nm2_junction_type:n:0\n"
        + "m2_driving_side:n:0\nm2_after_road:s:Private Avenue\nm2_ver:n:3\n"
        + "m5_full:n:1\nm5_type:n:31\nm5_turn_angle:n:45\nm5_junction_type:n:1\nm5_driving_side:n:0\nm5_ver:n:1\n"
        + "m9_full:n:1\nm9_type:n:12\nm9_ver:n:1\n"
        + "lg0_index:n:4\nlg0_lane_count:n:3\nlg0_lane_complete:n:1\nlg0_lane_positions:s:0,1,2\n"
        + "lg0_lane_directions:s:-90,0,1000\nlg0_lane_status:s:2,1,0\nlg0_lane_desc:s:a|b|c\n"
        + "lg0_lane_angles:s:-90|0,45|90\n"
        + "lg1_index:n:3\nlg1_lane_count:n:1\nlg1_lane_directions:s:0\nlg1_lane_status:s:2\n";

    /* ---------------- parser ---------------- */

    static void parser() throws Exception {
        TbtRoute r = route(ACTIVE);
        check(r.routeState() == 1 && r.integer("dist_dest_m", -9) == 12500, "numbers");
        int[] slots = r.maneuverSlots();
        check(slots.length == 3 && slots[0] == 2 && slots[2] == 9, "maneuver list");
        check("Private Avenue".equals(r.text("m2_after_road")), "string");
        /* not a routeguidance frame: rejected, nothing changes */
        TbtRoute x = new TbtRoute();
        byte[] b = frame("@coverart\ncrc:n:1\n");
        check(!x.apply(b, b.length) && x.rejected == 1 && !x.has("crc"), "other object");
        /* malformed lines are skipped */
        x = route("@routeguidance\nroute_state:n:1\nbad line\nroute_state:x:4\ndist_dest_m:n:12a\n"
            + "UPPER:n:1\nvisible_in_app:b:maybe\n:n:1\nk:nn:1\ncurrent_road:s:a:b:c\nok_bool:b:true\n");
        check(x.malformed == 7 && x.routeState() == 1 && !x.has("dist_dest_m"), "malformed " + x.malformed);
        check("a:b:c".equals(x.text("current_road")) && "1".equals(x.text("ok_bool")), "colon in value, bool");
        /* truncation: a frame cut in the middle of a record */
        String cut = ACTIVE.substring(0, ACTIVE.indexOf("m5_type:n:31") + "m5_type:n:".length());
        x = route(cut);
        check(x.malformed == 1 && !x.has("m5_type") && x.has("m5_full"), "truncated last record");
        TbtOutput o = TbtMapper.compute(x, 0);
        check(o.main.length == 1 && o.main[0] == TbtMapper.TURN, "truncated frame still maps the current maneuver");
        x = new TbtRoute();
        b = frame(ACTIVE);
        check(x.apply(b, 9) == false, "header only partly there");
        /* m<N>_full replaces the slot record: absent fields are absent */
        apply(r, "@routeguidance\nroute_generation:n:7\nm2_full:n:1\nm2_type:n:2\nm2_ver:n:4\n");
        check(r.integer("m2_type", -1) == 2 && !r.has("m2_turn_angle") && !r.has("m2_after_road"), "slot replaced");
        check(r.has("m5_type"), "other slots kept");
        /* lane slot clear */
        apply(r, "@routeguidance\nroute_generation:n:7\nlg1_index:n:-1\nlg1_lane_count:n:-1\nlg1_lane_directions:s:\n");
        check(r.integer("lg1_lane_count", 0) == -1, "lane cleared");
        /* new route generation: a fresh state (phone change, reroute reset) */
        apply(r, "@routeguidance\nroute_generation:n:8\nroute_state:n:1\n");
        check(!r.has("m5_type") && !r.has("maneuver_list") && !r.has("current_road"), "generation reset");
        /* route end clears maneuvers and lanes */
        r = route(ACTIVE);
        apply(r, "@routeguidance\nroute_generation:n:7\nroute_state:n:0\nmaneuver_count:n:0\ndisconnect_reason:s:new_identify\n");
        check(!r.has("m2_type") && !r.has("lg0_index") && !r.has("maneuver_list") && r.routeState() == 0, "route end");
        /* bounded */
        StringBuffer big = new StringBuffer("@routeguidance\n");
        for (int i = 0; i < TbtRoute.MAX_LINES + 50; i++) big.append("k").append(i % 900).append(":n:").append(i).append('\n');
        x = route(big.toString());
        check(x.malformed == 1, "line bound " + x.malformed);
        check(TbtRoute.slotOf("m12_type", null) == 12 && TbtRoute.slotOf("maneuver_list", null) == -1
            && TbtRoute.slotOf("m3_full", "_full") == 3 && TbtRoute.slotOf("m3_type", "_full") == -1, "slotOf");
        long huge = route("@routeguidance\ndist_dest_m:n:18446744073709551615\n").number("dist_dest_m", 0);
        check(huge == Long.MAX_VALUE, "u64 saturates");
    }

    /* ---------------- mapper ---------------- */

    static void mapper() throws Exception {
        TbtOutput o = TbtMapper.compute(route(ACTIVE), 0);
        check(o.active && o.main.length == 3, "three maneuvers");
        check(o.main[0] == TbtMapper.TURN && o.direction[0] == TbtMapper.DIR_LEFT, "left turn");
        check(o.main[1] == TbtMapper.ROUNDABOUT_TRS_RIGHT && o.direction[1] == 224, "roundabout exit 4 at +45 deg");
        check(o.main[2] == TbtMapper.ARRIVED && o.direction[2] == 0, "arrive");
        check(o.maneuverMeters == 350 && o.destinationMeters == 12500 && o.remainingSeconds == 1500, "numbers");
        check("Private Avenue".equals(o.turnTo) && "Secret Road".equals(o.road), "texts");
        check(o.maneuverState == 2, "prepare");
        /* lanes: the active lane event (index 4 = lg0), not lg1 */
        check(o.lanesShown && o.laneCount == 3, "lanes " + o.laneCount);
        check((o.laneDirection[0] & 0xFF) == 0x40 && (o.laneDirection[1] & 0xFF) == 0 && (o.laneDirection[2] & 0xFF) == 0xC0,
            "lane directions");
        check(o.laneInfo[0] == 2 && o.laneInfo[1] == 1 && o.laneInfo[2] == 0, "guidance info (1000: angles only, never highlighted)");
        check(o.laneSide[1].length == 1 && (o.laneSide[1][0] & 0xFF) == 0xE0, "side street of the straight lane");
        check(o.lanePosition[2] == 2, "positions");
        /* lanes hidden */
        TbtRoute r = route(ACTIVE);
        apply(r, "@routeguidance\nroute_generation:n:7\nlane_guidance_showing:n:0\n");
        check(!TbtMapper.compute(r, 0).lanesShown, "lanes hidden");
        /* future maneuver type: no info, never a guessed arrow */
        r = route("@routeguidance\nroute_generation:n:1\nroute_state:n:1\nmaneuver_list:s:0\nm0_full:n:1\nm0_type:n:77\n");
        o = TbtMapper.compute(r, 0);
        check(o.main[0] == TbtMapper.NO_INFO && o.direction[0] == 0 && o.maneuverState == 0, "future type");
        /* listed slot without data yet: no info */
        r = route("@routeguidance\nroute_generation:n:1\nroute_state:n:5\nmaneuver_list:s:4\nm4_full:n:1\nm4_ver:n:1\n");
        o = TbtMapper.compute(r, 0);
        check(o.main.length == 1 && o.main[0] == TbtMapper.RECALC_ROUTE, "rerouting without maneuver");
        /* table spot checks (donor ManeuverMapper rules) */
        check(eq(TbtMapper.map(2, 0, 0, 0, false), 13, 192), "right");
        check(eq(TbtMapper.map(4, 0, 0, 1, false), 25, 192) && eq(TbtMapper.map(4, 0, 0, 0, false), 25, 64), "u-turn by side");
        check(eq(TbtMapper.map(4, -170, 0, 0, true), 25, 64), "u-turn by angle");
        check(eq(TbtMapper.map(8, 30, 0, 0, true), 13, 224) && eq(TbtMapper.map(8, 0, 0, 1, false), 13, 32), "ramps");
        check(eq(TbtMapper.map(7, 0, 1, 1, false), 27, 64), "exit roundabout LHT");
        check(eq(TbtMapper.map(28, 0, 1, 0, false), 21, 0), "roundabout exit without angle");
        check(eq(TbtMapper.map(1, -90, 1, 0, true), 1, 0), "turn at a roundabout junction: no info");
        check(eq(TbtMapper.map(1, -90, 2, 0, true), 1, 0), "unknown junction type");
        check(eq(TbtMapper.map(11, 100, 0, 0, true), 13, 192) && eq(TbtMapper.map(11, 0, 0, 0, false), 13, 0), "start route");
        check(eq(TbtMapper.map(20, -130, 0, 0, true), 13, 96) && eq(TbtMapper.map(21, 50, 0, 0, true), 13, 224), "end of road");
        check(eq(TbtMapper.map(52, 0, 0, 0, false), 12, 64) && eq(TbtMapper.map(53, 0, 0, 0, false), 12, 192), "change highway");
        check(eq(TbtMapper.map(-1, 0, 0, 0, false), 0, 0), "not set");
        check(TbtMapper.fromAngle16(-180) == 128 && TbtMapper.fromAngle16(90) == 192 && TbtMapper.fromAngle16(1000) == 0, "dir16");
        check(TbtMapper.laneCode(-180) == 0x72 && TbtMapper.laneCode(180) == 0x92 && TbtMapper.laneCode(-23) == 0x20
            && TbtMapper.laneCode(22) == 0 && TbtMapper.laneCode(1000) == -1, "lane codes");
        check(TbtMapper.maneuverState(13, 0) == 1 && TbtMapper.maneuverState(13, 1) == 3 && TbtMapper.maneuverState(13, 3) == 4
            && TbtMapper.maneuverState(13, 9) == 0 && TbtMapper.maneuverState(1, 3) == 0, "maneuver state");
        /* time: remaining seconds, else from the ETA; never beyond 99:59 */
        r = route("@routeguidance\nroute_generation:n:1\nroute_state:n:1\neta_seconds:n:1000600\n");
        check(TbtMapper.compute(r, 1000000).remainingSeconds == 600, "eta fallback");
        r = route("@routeguidance\nroute_generation:n:1\nroute_state:n:1\ntime_remaining_seconds:n:999999\ndist_maneuver_m:n:-1\n");
        o = TbtMapper.compute(r, 0);
        check(o.remainingSeconds == -1 && o.maneuverMeters == -1, "out of range");
        r = route("@routeguidance\nroute_generation:n:1\nroute_state:n:1\ndist_dest_m:n:4294967295\n");
        check(TbtMapper.compute(r, 0).destinationMeters == -1, "u32 unknown");
        /* log text: numbers only */
        String d = TbtMapper.compute(route(ACTIVE), 0).describe();
        check(d.indexOf("Secret") < 0 && d.indexOf("Private") < 0 && d.indexOf("road=11 to=14") > 0, d);
        /* 0.8.0: the logged shape ignores distances and time, not the state or arrow */
        TbtOutput a = TbtMapper.compute(route(ACTIVE), 0), b = TbtMapper.compute(route(ACTIVE), 0);
        b.maneuverMeters = a.maneuverMeters + 7; b.destinationMeters = a.destinationMeters + 7; b.remainingSeconds = a.remainingSeconds + 60;
        check(a.shape().equals(b.shape()) && !a.describe().equals(b.describe()), "shape ignores distances");
        check(a.shape().indexOf("dm=") < 0 && a.shape().indexOf(" ms=") > 0, a.shape());
        b.maneuverState = a.maneuverState + 1;
        check(!a.shape().equals(b.shape()), "shape follows the maneuver state");
    }

    static boolean eq(int[] v, int main, int dir) { return v[0] == main && v[1] == dir; }

    /* ---------------- stock units ---------------- */

    static Object nullLog() throws Exception {
        return Class.forName("de.audi.atip.log.NullLogChannel").getMethod("getInstance", new Class[0]).invoke(null, new Object[0]);
    }

    static void units() throws Exception {
        Class lc = Class.forName("de.audi.atip.log.LogChannel");
        Object f = Class.forName("de.audi.tghu.navi.app.cluster.BAPDistanceFormatter").getConstructor(new Class[] { lc })
            .newInstance(new Object[] { nullLog() });
        ClusterTbt.Units u = new ClusterTbt.StockUnits((de.audi.tghu.navi.app.cluster.BAPDistanceFormatter) f);
        int[] none = u.turn(-1), zero = u.turn(0), dnone = u.destination(-1);
        check(none[0] == -1 && none[1] == 0 && zero[0] == -1 && dnone[0] == -1, "invalid distance = stock INVALID_HANDELED_BY_APPCOMBIBAP");
        StringBuffer seen = new StringBuffer();
        int[] meters = { 50, 350, 1500, 12500, 250000 };
        for (int i = 0; i < meters.length; i++) {
            int[] t = u.turn(meters[i]), d = u.destination(meters[i]);
            seen.append(meters[i]).append("m turn=").append(t[0]).append('/').append(t[1])
                .append(" dest=").append(d[0]).append('/').append(d[1]).append("; ");
            check(t[0] > 0 && d[0] > 0, "stock formatter value " + seen);
        }
        System.out.println("stock BAPDistanceFormatter (system unit " + de.audi.atip.metrics.Distance.getSystemUnit()
            + "): " + seen);
        if (de.audi.atip.metrics.Distance.getSystemUnit() == 1) {
            /* Metric, as the stock formatter writes it (first observed on both regions' stock.jar, A21 r4). */
            check(seen.toString().startsWith("50m turn=500/0 dest=500/0; 350m turn=3500/0 dest=3500/0; 1500m turn=15/1 dest=15/1; "
                + "12500m turn=130/1 dest=130/1;"), "metric values " + seen);
        }
    }

    /* ---------------- gate, socket, ownership ---------------- */

    static CombiBAPServiceNavi recorder() {
        return (CombiBAPServiceNavi) Proxy.newProxyInstance(CombiBAPServiceNavi.class.getClassLoader(),
            new Class[] { CombiBAPServiceNavi.class }, new InvocationHandler() {
                public Object invoke(Object p, Method m, Object[] a) {
                    StringBuffer s = new StringBuffer(m.getName());
                    for (int i = 0; a != null && i < a.length; i++) {
                        s.append(i == 0 ? '(' : ',');
                        Object v = a[i];
                        if (v instanceof CombiBAPNaviManeuverDescriptor[]) {
                            CombiBAPNaviManeuverDescriptor[] d = (CombiBAPNaviManeuverDescriptor[]) v;
                            s.append('[');
                            for (int j = 0; j < d.length; j++) s.append(d[j].mainElement).append('/').append(d[j].direction).append(' ');
                            s.append(']');
                        } else if (v instanceof CombiBAPNaviLaneGuidanceData[]) {
                            CombiBAPNaviLaneGuidanceData[] d = (CombiBAPNaviLaneGuidanceData[]) v;
                            s.append('[');
                            for (int j = 0; j < d.length; j++) s.append(d[j].laneDirection & 0xFF).append('/').append(d[j].guidanceInfo).append(' ');
                            s.append(']');
                        } else s.append(v);
                    }
                    s.append(')');
                    synchronized (calls) { calls.add(s.toString()); }
                    return null;
                }
            });
    }

    /** The calls hold these prefixes in this order (other calls may lie between). */
    static boolean order(String[] prefixes) {
        synchronized (calls) {
            int at = 0;
            for (int i = 0; i < calls.size() && at < prefixes.length; i++)
                if (((String) calls.get(i)).startsWith(prefixes[at])) at++;
            return at == prefixes.length;
        }
    }

    /** clearRoute alone: the stock route end values in the stock order. */
    static void clearRoute() throws Exception {
        calls.clear();
        TbtGate g = new TbtGate(recorder());
        ClusterTbt.clearRoute(g, null);
        check(order(new String[] { "updateRGStatus(0)", "updateTurnToInfo(,)", "updateDistanceToDestination(-1,0,false)",
            "updateTimeToDestination(15,1,-1)", "updateLaneGuidance(false,[])", "updateDistanceToNextManeuver(-1,0,false,0)",
            "updateManeuverDescriptor([])" }), "clear order " + calls);
        check(count("updateActiveRGType") == 0 && count("updateExitView") == 0, "no stock values yet: no repeat " + calls);
        g.updateActiveRGType(3);
        g.updateExitView(2, 5);
        calls.clear();
        ClusterTbt.clearRoute(g, null);
        check(order(new String[] { "updateRGStatus(0)", "updateActiveRGType(3)", "updateManeuverDescriptor([])",
            "updateExitView(2,5)" }), "clear repeats stock values " + calls);
    }

    static Field field(Class c, String name) throws Exception {
        for (; c != null; c = c.getSuperclass()) {
            try {
                Field f = c.getDeclaredField(name);
                f.setAccessible(true);
                return f;
            } catch (NoSuchFieldException next) { }
        }
        throw new NoSuchFieldException(name);
    }

    static Object listener() throws Exception {
        Object u = field(Class.forName("sun.misc.Unsafe"), "theUnsafe").get(null);
        Object l = u.getClass().getMethod("allocateInstance", new Class[] { Class.class })
            .invoke(u, new Object[] { Class.forName(COMBI) });
        field(l.getClass(), "logChannel").set(l, nullLog());
        Class lc = Class.forName("de.audi.atip.log.LogChannel");
        field(l.getClass(), "bapDistanceFormatter").set(l, Class.forName("de.audi.tghu.navi.app.cluster.BAPDistanceFormatter")
            .getConstructor(new Class[] { lc }).newInstance(new Object[] { nullLog() }));
        return l;
    }

    static int occurrences(String text, String what) {
        int n = 0;
        for (int i = text == null ? -1 : text.indexOf(what); i >= 0; i = text.indexOf(what, i + 1)) n++;
        return n;
    }

    static int count(String prefix) {
        int n = 0;
        synchronized (calls) {
            for (int i = 0; i < calls.size(); i++) if (((String) calls.get(i)).startsWith(prefix)) n++;
        }
        return n;
    }

    static String lastCall(String prefix) {
        synchronized (calls) {
            for (int i = calls.size() - 1; i >= 0; i--) if (((String) calls.get(i)).startsWith(prefix)) return (String) calls.get(i);
        }
        return null;
    }

    static void waitFor(String what, Cond c) throws Exception {
        long end = System.currentTimeMillis() + 10000;
        while (!c.ok()) {
            if (System.currentTimeMillis() > end) throw new AssertionError("timeout: " + what + " calls=" + calls);
            Thread.sleep(20);
        }
    }

    interface Cond { boolean ok() throws Exception; }

    static void send(OutputStream out, int type, byte[] payload, int seq) throws Exception {
        byte[] h = new byte[16];
        put32(h, 0, ClusterTbt.MAGIC);
        put32(h, 4, seq);
        h[8] = (byte) (type >> 8);
        h[9] = (byte) type;
        h[10] = 1;
        put32(h, 12, payload.length);
        out.write(h);
        out.write(payload);
        out.flush();
    }

    static void put32(byte[] b, int o, int v) {
        b[o] = (byte) (v >>> 24); b[o + 1] = (byte) (v >>> 16); b[o + 2] = (byte) (v >>> 8); b[o + 3] = (byte) v;
    }

    static Socket connect() throws Exception {
        long end = System.currentTimeMillis() + 10000;
        while (true) {
            try {
                return new Socket("127.0.0.1", ClusterTbt.port);
            } catch (java.io.IOException notYet) {
                if (System.currentTimeMillis() > end) throw notYet;
                Thread.sleep(50);
            }
        }
    }

    static void put(String path, String text) throws Exception {
        java.io.FileOutputStream out = new java.io.FileOutputStream(path);
        try { out.write(text.getBytes("US-ASCII")); } finally { out.close(); }
    }

    static void ownership(File dir) throws Exception {
        final Object l = listener();
        final CombiBAPServiceNavi real = recorder();
        /* The patched stock setCombiService installs the gate. */
        l.getClass().getMethod("setCombiService", new Class[] { CombiBAPServiceNavi.class }).invoke(l, new Object[] { real });
        final Object installed = field(l.getClass(), "combiservice").get(l);
        check(installed instanceof TbtGate && ((TbtGate) installed).real == real, "setCombiService wraps the service");
        final TbtGate g = (TbtGate) installed;
        /* Stock calls pass while not owned. */
        calls.clear();
        g.updateRGStatus(0);
        g.updateMapScale(1, true, 2, 3, false);
        check(count("updateRGStatus(0)") == 1 && count("updateMapScale") == 1, "pass-through");
        /* 0.7.21: the stock ActiveRGType and ExitView pass and are kept for repeats. */
        g.updateActiveRGType(2);
        g.updateExitView(1, 0);
        check(count("updateActiveRGType(2)") == 1 && count("updateExitView(1,0)") == 1, "pass-through kept values");
        calls.clear();

        /* Hook-side client: HELLO, a large foreign frame, then a route. */
        Socket s = connect();
        OutputStream out = s.getOutputStream();
        send(out, 0x0001, frame("ver:n:1\nproto:s:carplay_bus\n"), 1);
        send(out, 0x0048, new byte[100000], 2);
        send(out, 0x0020, frame(ACTIVE), 3);
        waitFor("owned", new Cond() { public boolean ok() { return g.owned() && count("updateTimeToDestination") > 0; } });
        check(count("updateRGStatus(1)") == 1, "RGStatus active");
        /* As the stock updateRGStatusAndType + setManeuverDescriptor: RGStatus, ActiveRGType, ManeuverDescriptor,
         * DistanceToNextManeuver, ExitView, so the stock BAP function sync (17, 39, 23, 18, 49) completes. */
        check(order(new String[] { "updateRGStatus(1)", "updateActiveRGType(2)", "updateManeuverDescriptor(",
            "updateDistanceToNextManeuver(", "updateExitView(1,0)" }), "route start order " + calls);
        check("updateManeuverDescriptor([13/64 21/224 3/0 ])".equals(lastCall("updateManeuverDescriptor")), lastCall("updateManeuverDescriptor"));
        check("updateLaneGuidance(true,[64/2 0/1 192/0 ])".equals(lastCall("updateLaneGuidance")), lastCall("updateLaneGuidance"));
        check("updateManeuverState(2)".equals(lastCall("updateManeuverState")), "state");
        check("updateTurnToInfo(Private Avenue,)".equals(lastCall("updateTurnToInfo")), "turn to");
        check("updateCurrentPositionInfo(Secret Road)".equals(lastCall("updateCurrentPositionInfo")), "road");
        String t = lastCall("updateTimeToDestination");
        check(t.startsWith("updateTimeToDestination(0,") && t.endsWith(",1500)"), t);
        String dn = lastCall("updateDistanceToNextManeuver");
        check(dn.endsWith(",false,0)") && !dn.startsWith("updateDistanceToNextManeuver(-1"), dn);
        /* Stock writes are dropped while the phone owns the page; others pass. */
        int before = calls.size();
        g.updateRGStatus(0);
        g.updateManeuverDescriptor(new CombiBAPNaviManeuverDescriptor[0]);
        g.updateDistanceToDestination(1, 2, false);
        g.updateActiveRGType(4);
        check(calls.size() == before + 1 && "updateActiveRGType(4)".equals(lastCall("update")), "gated stock writes dropped");
        check(g.dropped == 3, "dropped count");
        /* Same values again: nothing re-sent. */
        before = calls.size();
        send(out, 0x0020, frame(ACTIVE), 4);
        send(out, 0x0020, frame("@routeguidance\nroute_generation:n:7\ndist_maneuver_m:n:100\n"), 5);
        waitFor("distance update", new Cond() { public boolean ok() { return calls.size() > 0 && lastCall("update").startsWith("updateDistanceToNextManeuver"); } });
        check(calls.size() == before + 1, "only the changed distance " + calls.subList(before, calls.size()));
        /* A maneuver change alone: ManeuverDescriptor, then DistanceToNextManeuver and ExitView even though
         * they did not change (stock setManeuverDescriptor; function sync 23, 18, 49). */
        calls.clear();
        send(out, 0x0020, frame("@routeguidance\nroute_generation:n:7\nm2_full:n:1\nm2_type:n:2\nm2_ver:n:4\n"), 50);
        waitFor("maneuver update", new Cond() { public boolean ok() { return count("updateExitView") > 0; } });
        check(order(new String[] { "updateManeuverDescriptor([13/192 ", "updateDistanceToNextManeuver(", "updateExitView(1,0)" }),
            "maneuver change order " + calls);
        check(count("updateRGStatus") == 0 && count("updateActiveRGType") == 0, "no RGStatus on a maneuver change " + calls);
        /* Malformed and truncated frames do not break the stream. */
        send(out, 0x0020, frame("@routeguidance\ngarbage\nroute_state:n:\n"), 6);
        send(out, 0x0020, frame("@other\n"), 7);
        /* Route end: released, stock replay through setCombiService (updateAll), RGStatus 0 if stock had none. */
        calls.clear();
        send(out, 0x0020, frame("@routeguidance\nroute_generation:n:7\nroute_state:n:0\nmaneuver_count:n:0\n"), 8);
        waitFor("released", new Cond() { public boolean ok() { return !g.owned() && count("updateRGStatus(0)") > 0; } });
        check(field(l.getClass(), "combiservice").get(l) == g, "same gate after replay");
        check(count("updateTimeToDestination") >= 1 && count("updateManeuverDescriptor") >= 1, "stock updateAll replay " + calls);
        /* Stock route end values, whether the stock replay or clearRoute wrote them. */
        check("updateManeuverDescriptor([])".equals(lastCall("updateManeuverDescriptor")), "maneuvers cleared " + calls);
        check(lastCall("updateDistanceToNextManeuver").startsWith("updateDistanceToNextManeuver(-1,"), "distance cleared " + calls);
        check("updateLaneGuidance(false,[])".equals(lastCall("updateLaneGuidance")), "lanes cleared " + calls);
        check(lastCall("updateTimeToDestination").startsWith("updateTimeToDestination(15,"), "time cleared " + calls);
        /* (The stock updateActiveRGType needs the OSGi framework: in this test it throws inside the stock
         * listener, which catches it, so only ExitView is checked here; clearRoute() covers the repeat.) */
        check(count("updateExitView") >= 1, "ExitView " + calls);
        /* A new route (phone change: new generation) owns again. */
        calls.clear();
        send(out, 0x0020, frame(ACTIVE.replaceAll("route_generation:n:7", "route_generation:n:9")), 9);
        waitFor("owned again", new Cond() { public boolean ok() { return g.owned() && count("updateRGStatus(1)") == 1; } });
        /* Socket closed (phone gone, dio_manager restart): released. */
        s.close();
        waitFor("released on close", new Cond() { public boolean ok() { return !g.owned(); } });
        /* Reconnect: the hook's sticky replay, then a clear with new_identify. */
        s = connect();
        out = s.getOutputStream();
        send(out, 0x0020, frame(ACTIVE), 1);
        waitFor("owned after reconnect", new Cond() { public boolean ok() { return g.owned(); } });
        send(out, 0x0020, frame("@routeguidance\nroute_generation:n:10\nroute_state:n:0\nmaneuver_count:n:0\ndisconnect_reason:s:new_identify\n"), 2);
        waitFor("released on new identify", new Cond() { public boolean ok() { return !g.owned(); } });
        /* A newer connection while the old one is idle and open replaces it (the newest wins). */
        Socket old = s;
        s = connect();
        out = s.getOutputStream();
        waitFor("replaced", new Cond() { public boolean ok() throws Exception {
            String log = ClusterZoom.read(ClusterTbt.logPath, 65536); return log != null && log.indexOf("reason=replaced") > 0; } });
        send(out, 0x0020, frame(ACTIVE), 1);
        waitFor("owned on the newer link", new Cond() { public boolean ok() { return g.owned(); } });
        old.close();
        Thread.sleep(300);
        check(g.owned(), "old link closing does not release the newer one");
        send(out, 0x0020, frame("@routeguidance\nroute_generation:n:11\nroute_state:n:0\nmaneuver_count:n:0\ndisconnect_reason:s:new_identify\n"), 2);
        waitFor("released on the newer link", new Cond() { public boolean ok() { return !g.owned(); } });
        /* r5: a link with an active route is never replaced; the waiting one
         * (wired and wireless feeders both connect) is served once that route ends. */
        send(out, 0x0020, frame(ACTIVE.replaceAll("route_generation:n:7", "route_generation:n:12")), 3);
        waitFor("owned before a second feeder", new Cond() { public boolean ok() { return g.owned(); } });
        final int replacedBefore = occurrences(ClusterZoom.read(ClusterTbt.logPath, 65536), "reason=replaced");
        Socket second = connect();
        OutputStream secondOut = second.getOutputStream();
        send(secondOut, 0x0020, frame(ACTIVE.replaceAll("route_generation:n:7", "route_generation:n:20")), 1);
        Thread.sleep(1500);
        check(occurrences(ClusterZoom.read(ClusterTbt.logPath, 65536), "reason=replaced") == replacedBefore,
              "active link not replaced");
        check(g.owned(), "active link keeps the cluster");
        send(out, 0x0020, frame("@routeguidance\nroute_generation:n:12\nroute_state:n:0\nmaneuver_count:n:0\ndisconnect_reason:s:new_identify\n"), 4);
        waitFor("waiting link served after the route ends", new Cond() { public boolean ok() throws Exception {
            return occurrences(ClusterZoom.read(ClusterTbt.logPath, 65536), "reason=replaced") > replacedBefore && g.owned(); } });
        s.close();
        s = second;
        out = secondOut;
        send(out, 0x0020, frame("@routeguidance\nroute_generation:n:20\nroute_state:n:0\nmaneuver_count:n:0\ndisconnect_reason:s:new_identify\n"), 2);
        waitFor("released on the second feeder", new Cond() { public boolean ok() { return !g.owned(); } });
        /* Stale state of an old epoch is never applied. */
        int ep = ClusterTbt.currentEpoch();
        TbtOutput stale = TbtMapper.compute(route(ACTIVE), 0);
        ClusterTbt.submit(stale, ep - 1);
        check(!g.owned(), "old epoch ignored");
        /* Bad magic drops the link; the hook reconnects. */
        out.write(new byte[16]);
        out.flush();
        waitFor("bad magic closes", new Cond() { public boolean ok() throws Exception {
            String log = ClusterZoom.read(ClusterTbt.logPath, 65536); return log != null && log.indexOf("reason=bad-magic") > 0; } });
        s.close();
        /* Switch off: the socket closes and ownership is released. */
        s = connect();
        out = s.getOutputStream();
        send(out, 0x0020, frame(ACTIVE), 1);
        waitFor("owned before switch", new Cond() { public boolean ok() { return g.owned(); } });
        put(ClusterTbt.statePath, "vehicle=1\nzoom=1\ntbt=0\n");
        waitFor("switch off", new Cond() { public boolean ok() { return !g.owned(); } });
        s.close();
        Thread.sleep(2500);
        boolean refused = false;
        try { new Socket("127.0.0.1", ClusterTbt.port).close(); } catch (java.io.IOException e) { refused = true; }
        check(refused, "server closed while switched off");
        new File(ClusterTbt.statePath).delete();
        s = connect();
        s.close();
        /* Service removed: no gate, wrap(null) stays null. */
        check(ClusterTbt.wrap(null, null, null) == null, "null service");
    }

    public static void main(String[] args) throws Throwable {
        File dir = File.createTempFile("pcm4-tbt-", "");
        check(dir.delete() && dir.mkdir(), "temp dir");
        ClusterTbt.statePath = new File(dir, "flags").getPath();
        ClusterTbt.logPath = new File(dir, "rgd.log").getPath();
        ClusterTbt.port = 19000 + (int) (System.nanoTime() % 700);
        ClusterTbt.timeoutMs = 200;
        ClusterTbt.dispatch = new ClusterTbt.Dispatch() {
            public boolean post(Runnable job) { job.run(); return true; }
        };
        try {
            check(ClusterTbt.enabled(), "absent state = on");
            put(ClusterTbt.statePath, "vehicle=1\neap=0\nmotion=1\nzoom=1\ntbt=0\n");
            check(!ClusterTbt.enabled(), "tbt=0");
            put(ClusterTbt.statePath, "tbt=1\n");
            check(ClusterTbt.enabled(), "tbt=1");
            new File(ClusterTbt.statePath).delete();
            parser();
            mapper();
            units();
            clearRoute();
            ownership(dir);
            /* The log stays bounded and holds no street, destination or source text. */
            for (int i = 0; i < 2000; i++) ClusterTbt.log("x " + i);
            File log = new File(ClusterTbt.logPath);
            check(log.length() <= ClusterTbt.LOG_MAX + 512, "log bounded " + log.length());
            String text = ClusterZoom.read(log.getPath(), 65536);
            for (int i = 0; i < text.length(); i++) {
                char c = text.charAt(i);
                check(c == '\n' || (c >= ' ' && c < 127), "printable log");
            }
        } finally {
            ClusterTbt.stop = true;
            String text = ClusterZoom.read(ClusterTbt.logPath, 65536);
            if (text != null && (text.indexOf("Secret") >= 0 || text.indexOf("Private") >= 0 || text.indexOf("Hidden") >= 0
                    || text.indexOf("Maps") >= 0)) throw new AssertionError("log holds route text");
            File[] files = dir.listFiles();
            for (int i = 0; files != null && i < files.length; i++) files[i].delete();
            dir.delete();
        }
        System.out.println("ClusterTbtTest: ok (parser: malformed, truncated, slot records, generation, route end, bounds; "
            + "mapper: maneuvers, future types, roundabouts, lanes, state, time; stock formatter units; "
            + "patched setCombiService gate; stock function-sync order; socket server: foreign frames, dedupe, route end replay, phone change, "
            + "disconnect, reconnect epochs, newest link wins, bad magic, switch; bounded numeric log, logged only on a shape change)");
    }
}
