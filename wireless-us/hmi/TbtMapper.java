package local.pcm4;

/**
 * A21 r4 cluster turn-by-turn: TbtRoute (iAP2 route guidance as decoded by the
 * wireless hook) to the values of the Porsche navigation BAP service
 * (de.audi.atip.interapp.combi.bap.navi.CombiBAPServiceNavi). Pure; no I/O.
 *
 * Maneuver mainElement values are the stock CombiBAPConstantsNavi
 * MAIN_ELEMENT_* constants (identical in the CN and US lsd.jxe). Direction is
 * the BAP NavSD byte, 256 steps per turn counted counter-clockwise from
 * straight: 0 straight, 64 left, 128 U-turn, 192 right; the stock
 * AppConnectorNavi.getMappedManeuverMainElement uses 64 and 192 as the two
 * lateral directions. The iAP2 ManeuverType table and the angle rules are
 * those of the Audi MHI2 donor's ManeuverMapper (car-tested there); the
 * Porsche cluster's rendering of each value is a car-test item.
 */
final class TbtMapper {
    /* CombiBAPConstantsNavi.MAIN_ELEMENT_* */
    static final int NO_SYMBOL = 0, NO_INFO = 1, ARRIVED = 3, CALC_ROUTE = 9, RECALC_ROUTE = 10,
        FOLLOW_STREET = 11, CHANGE_LANE = 12, TURN = 13, ROUNDABOUT_TRS_RIGHT = 21, ROUNDABOUT_TRS_LEFT = 22,
        UTURN = 25, EXIT_ROUNDABOUT_TRS_RIGHT = 26, EXIT_ROUNDABOUT_TRS_LEFT = 27;
    static final int DIR_STRAIGHT = 0, DIR_SLIGHT_LEFT = 32, DIR_LEFT = 64, DIR_SHARP_LEFT = 96, DIR_UTURN = 128,
        DIR_SHARP_RIGHT = 160, DIR_RIGHT = 192, DIR_SLIGHT_RIGHT = 224;

    /* iAP2 ManeuverType */
    static final int MT_NO_TURN = 0, MT_LEFT = 1, MT_RIGHT = 2, MT_STRAIGHT = 3, MT_U_TURN = 4, MT_FOLLOW = 5,
        MT_ENTER_ROUNDABOUT = 6, MT_EXIT_ROUNDABOUT = 7, MT_OFF_RAMP = 8, MT_ON_RAMP = 9, MT_ARRIVE_END = 10,
        MT_START_ROUTE = 11, MT_ARRIVE = 12, MT_KEEP_LEFT = 13, MT_KEEP_RIGHT = 14, MT_ENTER_FERRY = 15,
        MT_EXIT_FERRY = 16, MT_CHANGE_FERRY = 17, MT_START_U_TURN = 18, MT_ROUNDABOUT_U_TURN = 19,
        MT_LEFT_AT_END = 20, MT_RIGHT_AT_END = 21, MT_HIGHWAY_OFF_LEFT = 22, MT_HIGHWAY_OFF_RIGHT = 23,
        MT_ARRIVE_LEFT = 24, MT_ARRIVE_RIGHT = 25, MT_U_TURN_POSSIBLE = 26, MT_ARRIVE_DIRECTIONS = 27,
        MT_ROUNDABOUT_EXIT_1 = 28, MT_ROUNDABOUT_EXIT_19 = 46, MT_SHARP_LEFT = 47, MT_SHARP_RIGHT = 48,
        MT_SLIGHT_LEFT = 49, MT_SLIGHT_RIGHT = 50, MT_CHANGE_HIGHWAY = 51, MT_CHANGE_HIGHWAY_LEFT = 52,
        MT_CHANGE_HIGHWAY_RIGHT = 53;
    static final int JUNCTION_INTERSECTION = 0, JUNCTION_ROUNDABOUT = 1, SIDE_LEFT = 1;

    /* iAP2 RouteGuidanceState */
    static final int RS_NOT_ACTIVE = 0, RS_ARRIVED = 2, RS_LOADING = 3, RS_LOCATING = 4, RS_REROUTING = 5;

    static final int MAX_MANEUVERS = 3;   // AppConnectorNavi fills maneuver_1..3
    static final int MAX_LANES = 8;
    static final int MAX_TEXT = 80;

    private TbtMapper() { }

    static TbtOutput compute(TbtRoute r, long nowSeconds) {
        TbtOutput o = new TbtOutput();
        o.routeState = r.routeState();
        o.active = o.routeState != RS_NOT_ACTIVE;
        o.generation = r.generation();
        if (!o.active) return o;

        int[] slots = r.maneuverSlots();
        o.listed = slots.length;
        int n = 0;
        int[] main = new int[MAX_MANEUVERS], dir = new int[MAX_MANEUVERS];
        for (int i = 0; i < slots.length && n < MAX_MANEUVERS; i++) {
            int s = slots[i];
            if (s < 0 || !r.has("m" + s + "_type")) {
                if (n == 0) break;             // the current maneuver is not known yet
                continue;
            }
            String p = "m" + s + "_";
            boolean angle = r.has(p + "turn_angle");
            int[] m = map(r.integer(p + "type", -1), r.integer(p + "turn_angle", 0), r.integer(p + "junction_type", -1),
                          r.integer(p + "driving_side", -1), angle);
            main[n] = m[0];
            dir[n] = m[1];
            if (n == 0) {
                o.type = r.integer(p + "type", -1);
                o.angle = angle ? r.integer(p + "turn_angle", 0) : Integer.MIN_VALUE;
                o.turnTo = clip(r.text(p + "after_road"));
            }
            n++;
        }
        if (n == 0) {
            main[0] = o.routeState == RS_REROUTING ? RECALC_ROUTE
                : o.routeState == RS_LOADING || o.routeState == RS_LOCATING ? CALC_ROUTE
                : o.routeState == RS_ARRIVED ? ARRIVED : NO_INFO;
            dir[0] = DIR_STRAIGHT;
            n = 1;
        } else if (o.routeState == RS_ARRIVED) {
            main[0] = ARRIVED;
        }
        o.main = new int[n];
        o.direction = new int[n];
        System.arraycopy(main, 0, o.main, 0, n);
        System.arraycopy(dir, 0, o.direction, 0, n);

        long d = r.number("dist_maneuver_m", -1);
        o.maneuverMeters = d < 0 || d > Integer.MAX_VALUE ? -1 : (int) d;
        d = r.number("dist_dest_m", -1);
        o.destinationMeters = d < 0 || d > Integer.MAX_VALUE ? -1 : (int) d;
        long remaining = r.number("time_remaining_seconds", -1);
        long eta = r.number("eta_seconds", -1);
        if (remaining < 0 && eta > 0 && nowSeconds > 0) remaining = eta > nowSeconds ? eta - nowSeconds : 0;
        o.remainingSeconds = remaining < 0 || remaining > 359999 ? -1 : remaining;
        o.road = clip(r.text("current_road"));
        if (o.turnTo == null) o.turnTo = "";
        int ms = r.integer("maneuver_state", -1);
        o.maneuverState = maneuverState(o.main[0], ms);
        lanes(r, o);
        return o;
    }

    /**
     * iAP2 RouteGuidanceManeuverState (0 continue, 1 initial, 2 prepare, 3 execute) to the stock
     * de.vw.mib.bap.generated.navsd.serializer.ManeuverState_Status STATE_* (0 init/unknown,
     * 1 follow, 2 prepare, 3 distance, 4 call for action).
     */
    static int maneuverState(int main, int iap) {
        if (main == NO_INFO || main == NO_SYMBOL) return 0;
        switch (iap) {
            case 0: return 1;
            case 1: return 3;
            case 2: return 2;
            case 3: return 4;
            default: return 0;
        }
    }

    static String clip(String s) {
        if (s == null) return null;
        return s.length() > MAX_TEXT ? s.substring(0, MAX_TEXT) : s;
    }

    /* ---- lanes ---- */

    static void lanes(TbtRoute r, TbtOutput o) {
        o.lanesShown = false;
        o.laneCount = 0;
        if (r.integer("lane_guidance_showing", 0) != 1) return;
        int index = r.integer("lane_guidance_index", -1);
        if (index < 0) return;
        int slot = -1;
        for (int s = 0; s < 64 && slot < 0; s++) {
            if (r.integer("lg" + s + "_index", -1) == index && r.integer("lg" + s + "_lane_count", -1) > 0) slot = s;
        }
        if (slot < 0) return;
        String p = "lg" + slot + "_";
        int count = r.integer(p + "lane_count", 0);
        if (count > MAX_LANES) count = MAX_LANES;
        int[] position = TbtRoute.ints(r.text(p + "lane_positions"), ',');
        int[] direction = TbtRoute.ints(r.text(p + "lane_directions"), ',');
        int[] status = TbtRoute.ints(r.text(p + "lane_status"), ',');
        int[][] angles = TbtRoute.lanes(r.text(p + "lane_angles"), count);
        short[] pos = new short[count], dirs = new short[count];
        byte[] info = new byte[count];
        byte[][] side = new byte[count][];
        int out = 0;
        for (int i = 0; i < count; i++) {
            boolean primary = i < direction.length && direction[i] >= -180 && direction[i] <= 180;
            int code = primary ? laneCode(direction[i]) : -1;
            for (int k = 0; code < 0 && k < angles[i].length; k++) code = laneCode(angles[i][k]);
            if (code < 0) continue;                                   // no usable geometry: not shown
            int v = i < position.length ? position[i] : i;
            pos[out] = (short) (v < 0 || v > 0x7FFF ? i : v);
            dirs[out] = (short) code;
            int st = i < status.length ? status[i] : 0;
            info[out] = (byte) (primary && st >= 0 && st <= 2 ? st : 0);
            side[out] = sideStreets(angles[i], code);
            out++;
        }
        if (out == 0) return;
        o.lanesShown = true;
        o.laneCount = out;
        o.lanePosition = pos;
        o.laneDirection = dirs;
        o.laneInfo = info;
        o.laneSide = side;
    }

    /* Donor BAPBridge LANE_DIR_NATIVE_*: nearest native angle wins (first on a tie). */
    private static final int[] LANE_ANGLES = { -180, -135, -90, -45, 0, 45, 90, 135, 180 };
    private static final int[] LANE_CODES = { 0x72, 0x60, 0x40, 0x20, 0x00, 0xE0, 0xC0, 0xA0, 0x92 };

    /** Lane angle (degrees, negative left) to the BAP lane direction byte; -1 if unusable. */
    static int laneCode(int angle) {
        if (angle < -180 || angle > 180) return -1;
        int best = 0, diff = 100000;
        for (int i = 0; i < LANE_ANGLES.length; i++) {
            int d = angle - LANE_ANGLES[i];
            if (d < 0) d = -d;
            if (d < diff) { diff = d; best = LANE_CODES[i]; }
        }
        return best;
    }

    private static byte[] sideStreets(int[] angles, int primary) {
        int[] codes = new int[angles.length];
        int n = 0;
        for (int i = 0; i < angles.length; i++) {
            int c = laneCode(angles[i]);
            if (c < 0 || c == primary) continue;
            boolean dup = false;
            for (int j = 0; j < n; j++) if (codes[j] == c) dup = true;
            if (!dup) codes[n++] = c;
        }
        for (int i = 1; i < n; i++) {
            int key = codes[i], j = i - 1;
            while (j >= 0 && codes[j] > key) { codes[j + 1] = codes[j]; j--; }
            codes[j + 1] = key;
        }
        byte[] out = new byte[n];
        for (int i = 0; i < n; i++) out[i] = (byte) codes[i];
        return out;
    }

    /* ---- maneuvers (donor ManeuverMapper rules) ---- */

    /** {mainElement, direction}. angle is JunctionElementExitAngle (negative left) when present. */
    static int[] map(int type, int angle, int junction, int side, boolean anglePresent) {
        if (!anglePresent) angle = 1000;
        if (junction < 0) junction = JUNCTION_INTERSECTION;
        boolean left = side == SIDE_LEFT;
        if (type < 0) return pair(NO_SYMBOL, DIR_STRAIGHT);
        if (type == MT_NO_TURN || type == MT_FOLLOW || type == MT_ENTER_FERRY || type == MT_CHANGE_FERRY)
            return pair(FOLLOW_STREET, DIR_STRAIGHT);
        if (type == MT_ARRIVE_END || type == MT_ARRIVE || type == MT_ARRIVE_DIRECTIONS) return pair(ARRIVED, DIR_STRAIGHT);
        if (type == MT_CHANGE_HIGHWAY_LEFT) return pair(CHANGE_LANE, DIR_LEFT);
        if (type == MT_CHANGE_HIGHWAY_RIGHT) return pair(CHANGE_LANE, DIR_RIGHT);
        if (type == MT_START_ROUTE || type == MT_EXIT_FERRY || type == MT_CHANGE_HIGHWAY) return pair(TURN, fromAngle(angle));
        if (type == MT_ROUNDABOUT_U_TURN) return pair(left ? ROUNDABOUT_TRS_LEFT : ROUNDABOUT_TRS_RIGHT, DIR_UTURN);
        if (type == MT_ENTER_ROUNDABOUT) return pair(TURN, left ? DIR_LEFT : DIR_RIGHT);
        if (junction != JUNCTION_INTERSECTION) {
            if (junction != JUNCTION_ROUNDABOUT) return pair(NO_INFO, DIR_STRAIGHT);
            if (type == MT_EXIT_ROUNDABOUT)
                return pair(left ? EXIT_ROUNDABOUT_TRS_LEFT : EXIT_ROUNDABOUT_TRS_RIGHT, left ? DIR_LEFT : DIR_RIGHT);
            if (type >= MT_ROUNDABOUT_EXIT_1 && type <= MT_ROUNDABOUT_EXIT_19)
                return pair(left ? ROUNDABOUT_TRS_LEFT : ROUNDABOUT_TRS_RIGHT, fromAngle16(angle));
            return pair(NO_INFO, DIR_STRAIGHT);
        }
        int dir;
        switch (type) {
            case MT_STRAIGHT: return pair(TURN, DIR_STRAIGHT);
            case MT_LEFT: return pair(TURN, DIR_LEFT);
            case MT_RIGHT: return pair(TURN, DIR_RIGHT);
            case MT_SLIGHT_LEFT: case MT_KEEP_LEFT: return pair(TURN, DIR_SLIGHT_LEFT);
            case MT_SLIGHT_RIGHT: case MT_KEEP_RIGHT: return pair(TURN, DIR_SLIGHT_RIGHT);
            case MT_SHARP_LEFT: return pair(TURN, DIR_SHARP_LEFT);
            case MT_SHARP_RIGHT: return pair(TURN, DIR_SHARP_RIGHT);
            case MT_U_TURN: case MT_START_U_TURN: case MT_U_TURN_POSSIBLE:
                if (directional(angle)) dir = angle < 0 ? DIR_LEFT : DIR_RIGHT;
                else dir = left ? DIR_RIGHT : DIR_LEFT;
                return pair(UTURN, dir);
            case MT_OFF_RAMP: case MT_ON_RAMP:
                return pair(TURN, (directional(angle) ? angle < 0 : left) ? DIR_SLIGHT_LEFT : DIR_SLIGHT_RIGHT);
            case MT_HIGHWAY_OFF_LEFT: return pair(TURN, DIR_SLIGHT_LEFT);
            case MT_HIGHWAY_OFF_RIGHT: return pair(TURN, DIR_SLIGHT_RIGHT);
            case MT_ARRIVE_LEFT: return pair(ARRIVED, DIR_LEFT);
            case MT_ARRIVE_RIGHT: return pair(ARRIVED, DIR_RIGHT);
            case MT_LEFT_AT_END:
                dir = DIR_LEFT;
                if (angle < 0 && angle >= -180) dir = angle >= -67 ? DIR_SLIGHT_LEFT : angle < -112 ? DIR_SHARP_LEFT : DIR_LEFT;
                return pair(TURN, dir);
            case MT_RIGHT_AT_END:
                dir = DIR_RIGHT;
                if (angle > 0 && angle <= 180) dir = angle <= 67 ? DIR_SLIGHT_RIGHT : angle > 112 ? DIR_SHARP_RIGHT : DIR_RIGHT;
                return pair(TURN, dir);
            default:
                return pair(NO_INFO, DIR_STRAIGHT);   // unknown or future maneuver type
        }
    }

    private static int[] pair(int main, int dir) { return new int[] { main, dir }; }

    private static boolean directional(int angle) { return angle != 0 && angle != 1000 && angle != -1000; }

    private static int fromAngle(int angle) {
        if (angle == 1000 || angle == -1000 || angle == 0) return DIR_STRAIGHT;
        if (angle < -180) return DIR_LEFT;
        if (angle > 180) return DIR_RIGHT;
        int m = angle < 0 ? -angle : angle;
        if (m <= 22) return DIR_STRAIGHT;
        if (m <= 67) return angle < 0 ? DIR_SLIGHT_LEFT : DIR_SLIGHT_RIGHT;
        if (m <= 112) return angle < 0 ? DIR_LEFT : DIR_RIGHT;
        return angle < 0 ? DIR_SHARP_LEFT : DIR_SHARP_RIGHT;
    }

    private static final int[] DIR16 = { 128, 112, 96, 80, 64, 48, 32, 16, 0, 240, 224, 208, 192, 176, 160, 144, 128 };

    /** Roundabout exit: nearest 22.5-degree bin of -180..180 (16-step direction codes). */
    static int fromAngle16(int angle) {
        if (angle == 1000 || angle == -1000) return DIR_STRAIGHT;
        int a = angle > 180 ? 180 : angle < -180 ? -180 : angle;
        int idx = (int) Math.floor((a + 180) / 22.5 + 0.5);
        return DIR16[idx < 0 ? 0 : idx > 16 ? 16 : idx];
    }
}
