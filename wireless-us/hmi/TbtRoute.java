package local.pcm4;

import java.util.Enumeration;
import java.util.Hashtable;
import java.util.Vector;

/**
 * A21 r4 cluster turn-by-turn: the route state carried by the wireless hook's
 * EVT_RGD_UPDATE frames (libcarplay_hook.so, routeguidance/rgd_hook.c).
 *
 * A frame is UTF-8 text: "@routeguidance", then "key:t:value" lines, t = n
 * (number), s (string) or b (boolean). Frames carry the keys that changed;
 * this class merges them:
 *   - a different route_generation starts an empty state;
 *   - "m<N>_full" replaces every m<N>_* key of slot N (the hook sends the
 *     complete slot record; absent fields are absent, not kept);
 *   - route_state 0 drops the maneuver and lane keys (route ended, phone
 *     disconnected, new identification or hook shutdown).
 * Malformed lines are skipped and counted, never fatal. No I/O here.
 */
final class TbtRoute {
    static final int MAX_LINES = 2048;
    static final int MAX_KEY = 64;
    static final int MAX_VALUE = 2048;
    static final int MAX_KEYS = 1024;

    private final Hashtable values = new Hashtable();
    private String generation;
    int frames, malformed, rejected;

    /** Applies one frame. False if it is not a routeguidance text frame (nothing changes). */
    boolean apply(byte[] data, int length) {
        String text;
        try {
            text = new String(data, 0, length, "UTF-8");
        } catch (Throwable bad) {
            rejected++;
            return false;
        }
        int end = text.indexOf('\n');
        String first = end < 0 ? text : text.substring(0, end);
        if (!"@routeguidance".equals(first.trim())) {
            rejected++;
            return false;
        }
        Vector keys = new Vector(), vals = new Vector();
        Hashtable fullSlots = new Hashtable();
        int start = end < 0 ? text.length() : end + 1, lines = 0;
        while (start < text.length() && lines < MAX_LINES) {
            int stop = text.indexOf('\n', start);
            if (stop < 0) stop = text.length();
            String line = text.substring(start, stop);
            start = stop + 1;
            lines++;
            if (line.length() == 0) continue;
            int a = line.indexOf(':');
            int b = a < 0 ? -1 : line.indexOf(':', a + 1);
            if (a <= 0 || b != a + 2 || a > MAX_KEY || !validKey(line, a)) { malformed++; continue; }
            char type = line.charAt(a + 1);
            String key = line.substring(0, a), value = line.substring(b + 1);
            if (value.length() > MAX_VALUE) value = value.substring(0, MAX_VALUE);
            if (type == 'n') {
                if (!numeric(value)) { malformed++; continue; }
            } else if (type == 'b') {
                if (!value.equals("true") && !value.equals("false")) { malformed++; continue; }
                value = value.equals("true") ? "1" : "0";
            } else if (type != 's') {
                malformed++;
                continue;
            }
            keys.addElement(key);
            vals.addElement(value);
            int slot = slotOf(key, "_full");
            if (slot >= 0) fullSlots.put(new Integer(slot), key);
        }
        if (start < text.length()) malformed++;   // over MAX_LINES: the rest is dropped
        frames++;
        int g = keys.indexOf("route_generation");
        if (g >= 0) {
            String next = (String) vals.elementAt(g);
            if (generation != null && !generation.equals(next)) values.clear();
            generation = next;
        }
        if (!fullSlots.isEmpty()) {
            Vector drop = new Vector();
            for (Enumeration e = values.keys(); e.hasMoreElements();) {
                String key = (String) e.nextElement();
                int slot = slotOf(key, null);
                if (slot >= 0 && fullSlots.containsKey(new Integer(slot))) drop.addElement(key);
            }
            for (int i = 0; i < drop.size(); i++) values.remove(drop.elementAt(i));
        }
        for (int i = 0; i < keys.size(); i++) {
            if (values.size() >= MAX_KEYS && !values.containsKey(keys.elementAt(i))) { malformed++; continue; }
            values.put(keys.elementAt(i), vals.elementAt(i));
        }
        if (routeState() == 0) clearRoute();
        return true;
    }

    /** The whole state is gone (socket closed): the next frame starts fresh. */
    void reset() {
        values.clear();
        generation = null;
    }

    private void clearRoute() {
        Vector drop = new Vector();
        for (Enumeration e = values.keys(); e.hasMoreElements();) {
            String key = (String) e.nextElement();
            if (slotOf(key, null) >= 0 || key.startsWith("lg") || key.equals("maneuver_list")) drop.addElement(key);
        }
        for (int i = 0; i < drop.size(); i++) values.remove(drop.elementAt(i));
    }

    private static boolean validKey(String line, int end) {
        for (int i = 0; i < end; i++) {
            char c = line.charAt(i);
            if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) return false;
        }
        return true;
    }

    private static boolean numeric(String value) {
        int n = value.length(), i = 0;
        if (n == 0 || n > 20) return false;
        if (value.charAt(0) == '-') { if (n == 1) return false; i = 1; }
        for (; i < n; i++) if (value.charAt(i) < '0' || value.charAt(i) > '9') return false;
        return true;
    }

    /** Slot of "m<N>_<suffix>" (any suffix when suffix is null), else -1. */
    static int slotOf(String key, String suffix) {
        if (key.length() < 3 || key.charAt(0) != 'm') return -1;
        int i = 1, slot = 0;
        while (i < key.length() && i < 4 && key.charAt(i) >= '0' && key.charAt(i) <= '9') {
            slot = slot * 10 + (key.charAt(i) - '0');
            i++;
        }
        if (i == 1 || i >= key.length() || key.charAt(i) != '_') return -1;
        if (suffix != null && !key.substring(i).equals(suffix)) return -1;
        return slot;
    }

    boolean has(String key) { return values.containsKey(key); }

    String text(String key) {
        Object v = values.get(key);
        return v == null ? null : (String) v;
    }

    long number(String key, long missing) {
        String v = text(key);
        if (v == null || !numeric(v)) return missing;
        try {
            if (v.length() >= 20) return v.charAt(0) == '-' ? Long.MIN_VALUE : Long.MAX_VALUE;
            return Long.parseLong(v);
        } catch (NumberFormatException overflow) {
            return v.charAt(0) == '-' ? Long.MIN_VALUE : Long.MAX_VALUE;
        }
    }

    int integer(String key, int missing) {
        long v = number(key, missing);
        return v > Integer.MAX_VALUE ? Integer.MAX_VALUE : v < Integer.MIN_VALUE ? Integer.MIN_VALUE : (int) v;
    }

    int routeState() { return integer("route_state", 0); }

    /** maneuver_list as slot numbers in phone order; empty if absent or empty. */
    int[] maneuverSlots() { return ints(text("maneuver_list"), ','); }

    String generation() { return generation; }

    /** Comma (or other) separated integers; malformed entries become Integer.MIN_VALUE. */
    static int[] ints(String text, char separator) {
        if (text == null || text.length() == 0) return new int[0];
        int count = 1;
        for (int i = 0; i < text.length(); i++) if (text.charAt(i) == separator) count++;
        if (count > 64) count = 64;
        int[] out = new int[count];
        int start = 0;
        for (int i = 0; i < count; i++) {
            int stop = text.indexOf(separator, start);
            if (stop < 0) stop = text.length();
            String part = text.substring(start, stop).trim();
            start = stop + 1;
            out[i] = Integer.MIN_VALUE;
            if (numeric(part) && part.length() < 11) {
                try { out[i] = Integer.parseInt(part); } catch (NumberFormatException ignored) { }
            }
        }
        return out;
    }

    /** "a,b|c|..." per lane; a lane without angles is an empty array. */
    static int[][] lanes(String text, int count) {
        int[][] out = new int[count < 0 ? 0 : count][];
        int start = 0;
        for (int i = 0; i < out.length; i++) {
            if (text == null || start > text.length()) { out[i] = new int[0]; continue; }
            int stop = text.indexOf('|', start);
            if (stop < 0) stop = text.length();
            out[i] = ints(text.substring(start, stop), ',');
            start = stop + 1;
        }
        return out;
    }
}
