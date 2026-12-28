/*
 * PCM4 app framework core. GPL-3.0-only.
 */
package local.pcm4;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.util.Hashtable;
import java.util.Vector;

/**
 * Files of the app framework. The HMI only reads /mnt/persist; every change
 * there goes through the root keeper (pcm4ac-iap2-align.sh, which runs
 * pcm4ac-apps.sh keeper) as lines in /tmp/pcm4ac-apps-request:
 *
 *   enabled ID 0|1        fails ID N           open ID STAMP
 *   settled ID STAMP      closed ID            set ID KEY VALUE
 *   put ID NAME SEQ       del ID NAME          end
 *
 * Every line is idempotent; the file is rewritten whole with every line of
 * this boot not yet seen applied, and ends with "end" (a file without it is
 * still being written). What this boot asked for also holds in memory, so the
 * list shows it at once and a unit without the keeper (wired only) keeps it
 * until the next restart.
 *
 * Persistent layout (written by pcm4ac-apps.sh):
 *   /mnt/persist/pcm4-apps/<id>/app.properties, app.jar   installed apps
 *   /mnt/persist/pcm4-apps/allowed.list                   "<sha256> <id>" of each app.jar
 *   /mnt/persist/pcm4-apps/off                            kill switch (also /tmp/pcm4ac-apps-off)
 *   /mnt/persist/pcm4-apps/state/<id>.conf                enabled=, fails=, why=
 *   /mnt/persist/pcm4-apps/state/<id>.settings            KEY=VALUE
 *   /mnt/persist/pcm4-apps-data/<id>/<name>               Storage
 */
final class Pcm4acAppsStore {
    /** Overridden by the host tests only. */
    static String persist = "/mnt/persist", tmp = "/tmp";

    static final int MAX_JAR = 524288, MAX_REQUEST = 8192;
    static final long LOG_CAP = 65536L;

    static String apps() { return persist + "/pcm4-apps"; }
    static String data() { return persist + "/pcm4-apps-data"; }
    static String state() { return apps() + "/state"; }
    static String request() { return tmp + "/pcm4ac-apps-request"; }
    static String ramData() { return tmp + "/pcm4ac-apps-data"; }
    static String pictures() { return tmp + "/pcm4ac-apps-pic"; }
    static String log() { return tmp + "/pcm4ac-apps.log"; }
    static String health() { return tmp + "/pcm4ac-apps-health"; }
    static String startupFlag() { return tmp + "/startupFinishedFlag"; }
    static String regionConf() { return persist.equals("/mnt/persist") ? "/mnt/app/root/pcm4-wireless/region.conf" : tmp + "/region.conf"; }

    /** This boot's requests: key ("verb id [name]") -> line, in order. */
    private final Vector order = new Vector();
    private final Hashtable lines = new Hashtable();
    /** This boot's view: "enabled id", "fails id", "set id key", "data id name" -> value ("" = deleted). */
    private final Hashtable mine = new Hashtable();
    /** Sequence on put lines: a rewritten file changes the request, so the keeper copies it again. */
    private int puts;

    /* ---------------- reading ---------------- */

    static boolean off() {
        return new File(apps() + "/off").exists() || new File(tmp + "/pcm4ac-apps-off").exists();
    }

    static boolean startupFinished() {
        return new File(startupFlag()).exists();
    }

    /** Folder names of installed apps (sorted, valid ids only, at most 32). */
    static String[] installed() {
        String[] all = new File(apps()).list();
        if (all == null) return new String[0];
        Vector ids = new Vector();
        for (int i = 0; i < all.length && ids.size() < 32; i++) {
            String n = all[i];
            if (n.length() == 0 || !Pcm4acAppsManifest.token(n, 24, false) || n.equals("state")) continue;
            if (!new File(apps() + "/" + n + "/app.properties").isFile()) continue;
            int at = 0;
            while (at < ids.size() && ((String)ids.elementAt(at)).compareTo(n) < 0) at++;
            ids.insertElementAt(n, at);
        }
        String[] r = new String[ids.size()];
        ids.copyInto(r);
        return r;
    }

    static byte[] manifest(String id) {
        return readBytes(apps() + "/" + id + "/app.properties", Pcm4acAppsManifest.MAX_BYTES + 1);
    }

    /** The sha256 the allow list holds for id, or null. */
    static String allowed(String id) {
        String text = readText(apps() + "/allowed.list", 8192);
        if (text == null) return null;
        Vector rows = rows(text);
        for (int i = 0; i < rows.size(); i++) {
            String row = (String)rows.elementAt(i);
            int sp = row.indexOf(' ');
            if (sp == 64 && row.substring(65).trim().equals(id)) return row.substring(0, 64);
        }
        return null;
    }

    /** MU from the installed wireless region.conf (mu=MU1476), or null. */
    static String mu() {
        String v = value(readText(regionConf(), 4096), "mu");
        return v != null && v.length() <= 8 && Pcm4acAppsManifest.token(v, 8, true) ? v : null;
    }

    /** enabled: persisted state, overridden by this boot's requests. Default off. */
    boolean enabled(String id) {
        String v = (String)mine.get("enabled " + id);
        if (v == null) v = value(readText(state() + "/" + id + ".conf", 1024), "enabled");
        return "1".equals(v);
    }

    int fails(String id) {
        String v = (String)mine.get("fails " + id);
        if (v == null) v = value(readText(state() + "/" + id + ".conf", 1024), "fails");
        int n = v == null ? 0 : Pcm4acAppsManifest.number(v);
        return n < 0 ? 0 : n;
    }

    /** Why the app was switched off by the core (crash, throw, timeout, memory, load), or null. */
    String why(String id) {
        if (mine.get("enabled " + id) != null) return (String)mine.get("why " + id);
        String v = value(readText(state() + "/" + id + ".conf", 1024), "why");
        return v != null && Pcm4acAppsManifest.token(v, 12, false) ? v : null;
    }

    String setting(String id, String key) {
        String v = (String)mine.get("set " + id + " " + key);
        if (v == null) v = value(readText(state() + "/" + id + ".settings", 2048), key);
        return v;
    }

    /* ---------------- requests ---------------- */

    synchronized boolean setEnabled(String id, boolean on, String why) {
        mine.put("enabled " + id, on ? "1" : "0");
        if (why != null) mine.put("why " + id, why); else mine.remove("why " + id);
        if (on) setFailsLocked(id, 0);
        return queue("enabled " + id, "enabled " + id + " " + (on ? 1 : 0) + (why != null ? " " + why : ""));
    }

    synchronized boolean setFails(String id, int n) {
        return setFailsLocked(id, n);
    }

    private boolean setFailsLocked(String id, int n) {
        mine.put("fails " + id, String.valueOf(n));
        return queue("fails " + id, "fails " + id + " " + n);
    }

    synchronized boolean setSetting(String id, String key, String value) {
        mine.put("set " + id + " " + key, value);
        return queue("set " + id + " " + key, "set " + id + " " + key + " " + value);
    }

    synchronized boolean opened(String id, long stamp) {
        remove("closed " + id);
        return queue("open " + id, "open " + id + " " + (stamp / 1000L));
    }

    synchronized boolean settled(String id, long stamp) {
        return queue("settled " + id, "settled " + id + " " + (stamp / 1000L));
    }

    synchronized boolean closed(String id) {
        remove("open " + id);
        remove("settled " + id);
        return queue("closed " + id, "closed " + id);
    }

    /* ---------------- storage ---------------- */

    static boolean fileName(String name) {
        return name != null && name.length() > 0 && Pcm4acAppsManifest.token(name, 32, true)
            && name.charAt(0) != '.' && name.indexOf("..") < 0 && name.toLowerCase().equals(name);
    }

    synchronized byte[] readData(String id, String name) {
        if (!fileName(name)) return null;
        if ("".equals(mine.get("data " + id + " " + name))) return null;
        byte[] b = readBytes(ramData() + "/" + id + "/" + name, local.pcm4.api.Storage.MAX_FILE + 1);
        if (b == null) b = readBytes(data() + "/" + id + "/" + name, local.pcm4.api.Storage.MAX_FILE + 1);
        return b == null || b.length > local.pcm4.api.Storage.MAX_FILE ? null : b;
    }

    /** Bytes of the app's files as this boot sees them. */
    synchronized int dataSize(String id, String except) {
        Hashtable seen = new Hashtable();
        int total = 0;
        String[] dirs = { ramData() + "/" + id, data() + "/" + id };
        for (int d = 0; d < dirs.length; d++) {
            String[] names = new File(dirs[d]).list();
            for (int i = 0; names != null && i < names.length; i++) {
                if (seen.get(names[i]) != null || names[i].equals(except) || !fileName(names[i])) continue;
                seen.put(names[i], names[i]);
                if ("".equals(mine.get("data " + id + " " + names[i]))) continue;
                total += (int)Math.min(new File(dirs[d] + "/" + names[i]).length(), 1L << 20);
            }
        }
        return total;
    }

    synchronized int dataCount(String id, String except) {
        Hashtable seen = new Hashtable();
        String[] dirs = { ramData() + "/" + id, data() + "/" + id };
        for (int d = 0; d < dirs.length; d++) {
            String[] names = new File(dirs[d]).list();
            for (int i = 0; names != null && i < names.length; i++) {
                if (names[i].equals(except) || !fileName(names[i])) continue;
                if ("".equals(mine.get("data " + id + " " + names[i]))) continue;
                seen.put(names[i], names[i]);
            }
        }
        return seen.size();
    }

    synchronized boolean writeData(String id, String name, byte[] data) {
        if (!fileName(name) || data == null || data.length > local.pcm4.api.Storage.MAX_FILE) return false;
        if (dataCount(id, name) >= local.pcm4.api.Storage.MAX_FILES) return false;
        if (dataSize(id, name) + data.length > local.pcm4.api.Storage.MAX_TOTAL) return false;
        File dir = new File(ramData() + "/" + id);
        if (!dir.isDirectory() && !dir.mkdirs()) return false;
        try {
            write(ramData() + "/" + id + "/" + name, data);
        } catch (IOException failed) {
            return false;
        }
        mine.put("data " + id + " " + name, "1");
        remove("del " + id + " " + name);
        return queue("put " + id + " " + name, "put " + id + " " + name + " " + (++puts));
    }

    synchronized boolean deleteData(String id, String name) {
        if (!fileName(name)) return false;
        new File(ramData() + "/" + id + "/" + name).delete();
        mine.put("data " + id + " " + name, "");
        remove("put " + id + " " + name);
        return queue("del " + id + " " + name, "del " + id + " " + name);
    }

    /* ---------------- request file ---------------- */

    private void remove(String key) {
        if (lines.remove(key) != null) order.removeElement(key);
    }

    private int requestSize() {
        int size = 4;
        for (int i = 0; i < order.size(); i++) size += ((String)lines.get(order.elementAt(i))).length() + 1;
        return size;
    }

    /** Adds or replaces one line and rewrites the request file; false when it could not be written. */
    private boolean queue(String key, String line) {
        remove(key);
        lines.put(key, line);
        order.addElement(key);
        // Keep the file small: the oldest lines go first (the keeper has had them for a while).
        while (order.size() > 96 || requestSize() > MAX_REQUEST - 64) {
            lines.remove(order.elementAt(0));
            order.removeElementAt(0);
        }
        StringBuffer b = new StringBuffer();
        for (int i = 0; i < order.size(); i++) b.append((String)lines.get(order.elementAt(i))).append('\n');
        b.append("end\n");
        try {
            write(request(), b.toString().getBytes("US-ASCII"));
            return true;
        } catch (IOException failed) {
            return false;
        }
    }

    /* ---------------- log ---------------- */

    private static final Object LOG_LOCK = new Object();

    /** Appends lines (each already filtered) to the log; restarts it past LOG_CAP. */
    static void appendLog(String text) {
        synchronized (LOG_LOCK) {
            try {
                File f = new File(log());
                boolean restart = f.length() > LOG_CAP;
                FileOutputStream out = new FileOutputStream(f.getPath(), !restart);
                try {
                    if (restart) out.write("PCM4APPSLOG1 restarted\n".getBytes("US-ASCII"));
                    out.write(text.getBytes("US-ASCII"));
                } finally {
                    out.close();
                }
            } catch (Throwable ignored) {
                // Logging never stops the caller.
            }
        }
    }

    /* ---------------- helpers ---------------- */

    /** In place (truncate, write, close): File.renameTo fails on the unit's J9. */
    static void write(String path, byte[] data) throws IOException {
        FileOutputStream out = new FileOutputStream(path);
        try {
            out.write(data);
        } finally {
            out.close();
        }
    }

    /** Up to max bytes of a regular file; null when absent or unreadable. */
    static byte[] readBytes(String path, int max) {
        FileInputStream in = null;
        try {
            File f = new File(path);
            if (!f.isFile()) return null;
            long length = f.length();
            int want = (int)Math.min(length, (long)max);
            in = new FileInputStream(f);
            byte[] b = new byte[want];
            int n = 0, r;
            while (n < want && (r = in.read(b, n, want - n)) > 0) n += r;
            if (n == want) return b;
            byte[] out = new byte[n];
            System.arraycopy(b, 0, out, 0, n);
            return out;
        } catch (Throwable unreadable) {
            return null;
        } finally {
            try { if (in != null) in.close(); } catch (IOException ignored) { }
        }
    }

    static String readText(String path, int max) {
        byte[] b = readBytes(path, max);
        if (b == null) return null;
        StringBuffer s = new StringBuffer(b.length);
        for (int i = 0; i < b.length; i++) s.append((char)(b[i] & 0x7F));
        return s.toString();
    }

    static Vector rows(String text) {
        Vector out = new Vector();
        int at = 0;
        while (at < text.length()) {
            int end = text.indexOf('\n', at);
            if (end < 0) end = text.length();
            String line = text.substring(at, end).trim();
            if (line.length() > 0 && line.charAt(0) != '#') out.addElement(line);
            at = end + 1;
        }
        return out;
    }

    /** The value of the last "key=value" line, or null. */
    static String value(String text, String key) {
        if (text == null) return null;
        Vector r = rows(text);
        String found = null;
        for (int i = 0; i < r.size(); i++) {
            String line = (String)r.elementAt(i);
            if (line.startsWith(key + "=")) found = line.substring(key.length() + 1).trim();
        }
        return found;
    }
}
