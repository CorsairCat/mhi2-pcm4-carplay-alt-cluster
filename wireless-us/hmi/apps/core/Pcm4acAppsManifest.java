/*
 * PCM4 app framework core. GPL-3.0-only.
 */
package local.pcm4;

import java.util.Vector;

/**
 * app.properties of one installed app (framework/DESIGN.md section 3), parsed
 * and checked without loading anything of the app. Pure: no file access.
 *
 *   id=carapp                  [a-z0-9-]{1,24}, equals the folder name
 *   name=Car app               shown in the list; name.de=, name.zh_CN=, ... optional
 *   version=1.0.0              [A-Za-z0-9.-]{1,16}
 *   api=1                      Host API level; refused above Pcm4acApps.LEVEL
 *   type=java                  only java in this core (native: refused)
 *   entry=local.pcm4.carapp.CarApp
 *   families=cn,us             optional: jar families it was tested on
 *   mus=MU1476,MU1101          optional: only on these MUs
 *   needs=vehicle,storage      parts it uses (vehicle, storage, settings, log, surface)
 *   setting.KEY.values=a,b,c   up to 6 settings rows, 2..8 values each, [A-Za-z0-9._-]{1,32}
 *   setting.KEY.default=a
 *   setting.KEY.name=Units     (setting.KEY.name.de= ... optional)
 *   setting.KEY.labels=Auto,Metric,Imperial   optional, one per value (labels.de= ... optional)
 *
 * Unknown keys are ignored; a bad or missing required key makes the manifest
 * invalid (error() says which, without any of the file's text).
 */
final class Pcm4acAppsManifest {
    static final int MAX_BYTES = 4096, MAX_SETTINGS = 6, MAX_VALUES = 8;
    static final String[] NEEDS = { "vehicle", "storage", "settings", "log", "surface" };
    /** Language suffixes of name.* and labels.*, in Pcm4acPage.Text column order (0 = no suffix). */
    static final String[] LANGS = { "", "de", "fr", "it", "es", "zh_CN", "zh_TW", "ja", "ru" };

    String id, version, type, entry;
    int api = -1;
    final String[] names = new String[LANGS.length];
    String[] families = new String[0], mus = new String[0], needs = new String[0];
    final Vector settings = new Vector();
    private String error;

    static final class Setting {
        String key, def;
        String[] values;
        final String[] names = new String[LANGS.length];
        final String[][] labels = new String[LANGS.length][];

        String name(int column) {
            return names[column] != null ? names[column] : names[0] != null ? names[0] : key;
        }

        /** The label of value v in a column; the value itself when there is none. */
        String label(String v, int column) {
            for (int i = 0; i < values.length; i++) {
                if (!values[i].equals(v)) continue;
                String[] l = labels[column] != null ? labels[column] : labels[0];
                return l != null && i < l.length ? l[i] : v;
            }
            return v;
        }

        int index(String v) {
            for (int i = 0; i < values.length; i++) if (values[i].equals(v)) return i;
            return -1;
        }
    }

    /** null when valid, else a short reason ("bad id", "api 2", ...). */
    String error() { return error; }

    String name(int column) {
        if (column >= 0 && column < names.length && names[column] != null) return names[column];
        return names[0] != null ? names[0] : id;
    }

    boolean needs(String part) {
        for (int i = 0; i < needs.length; i++) if (needs[i].equals(part)) return true;
        return false;
    }

    Setting setting(String key) {
        for (int i = 0; i < settings.size(); i++) {
            Setting s = (Setting)settings.elementAt(i);
            if (s.key.equals(key)) return s;
        }
        return null;
    }

    /** Parses data (the file's bytes); folder is the app folder name. Never throws. */
    static Pcm4acAppsManifest parse(byte[] data, String folder, int level, String family, String mu) {
        Pcm4acAppsManifest m = new Pcm4acAppsManifest();
        try {
            m.error = m.read(data, folder, level, family, mu);
        } catch (Throwable bad) {
            m.error = "unreadable";
        }
        return m;
    }

    private String read(byte[] data, String folder, int level, String family, String mu) throws Exception {
        if (data == null) return "no app.properties";
        if (data.length > MAX_BYTES) return "app.properties too big";
        String text = new String(data, "UTF-8");
        int at = 0;
        while (at < text.length()) {
            int end = text.indexOf('\n', at);
            if (end < 0) end = text.length();
            String line = text.substring(at, end).trim();
            at = end + 1;
            if (line.length() == 0 || line.charAt(0) == '#') continue;
            int eq = line.indexOf('=');
            if (eq <= 0) continue;
            String key = line.substring(0, eq).trim(), value = line.substring(eq + 1).trim();
            if (key.equals("id")) id = value;
            else if (key.equals("version")) version = value;
            else if (key.equals("type")) type = value;
            else if (key.equals("entry")) entry = value;
            else if (key.equals("api")) api = number(value);
            else if (key.equals("families")) families = list(value);
            else if (key.equals("mus")) mus = list(value);
            else if (key.equals("needs")) needs = list(value);
            else if (key.equals("name")) names[0] = text(value);
            else if (key.startsWith("name.")) {
                int c = lang(key.substring(5));
                if (c > 0) names[c] = text(value);
            } else if (key.startsWith("setting.")) {
                String r = setting(key.substring(8), value);
                if (r != null) return r;
            }
        }
        if (id == null || !token(id, 24, false) || id.length() == 0) return "bad id";
        if (folder != null && !id.equals(folder)) return "id is not the folder name";
        if (names[0] == null) return "no name";
        if (version == null || !token(version, 16, true)) return "bad version";
        if (api < 1) return "bad api";
        if (api > level) return "api " + api;
        if (!"java".equals(type)) return "native".equals(type) ? "native apps not supported" : "bad type";
        if (entry == null || !className(entry)) return "bad entry";
        for (int i = 0; i < needs.length; i++) {
            boolean known = false;
            for (int j = 0; j < NEEDS.length; j++) if (NEEDS[j].equals(needs[i])) known = true;
            if (!known) return "needs " + (needs[i].length() <= 12 && token(needs[i], 12, false) ? needs[i] : "?");
        }
        if (families.length > 0 && !contains(families, family)) return "not for this family";
        if (mus.length > 0 && !contains(mus, mu)) return "not for this MU";
        for (int i = 0; i < settings.size(); i++) {
            Setting s = (Setting)settings.elementAt(i);
            if (s.values == null || s.values.length < 2 || s.values.length > MAX_VALUES) return "bad setting values";
            for (int j = 0; j < s.values.length; j++) {
                if (!token(s.values[j], 32, true) || s.values[j].length() == 0) return "bad setting values";
                for (int k = 0; k < j; k++) if (s.values[k].equals(s.values[j])) return "bad setting values";
            }
            if (s.def == null) s.def = s.values[0];
            if (s.index(s.def) < 0) return "bad setting default";
            for (int c = 0; c < LANGS.length; c++)
                if (s.labels[c] != null && s.labels[c].length != s.values.length) return "bad setting labels";
        }
        return null;
    }

    private String setting(String rest, String value) {
        int dot = rest.indexOf('.');
        if (dot <= 0) return null;
        String key = rest.substring(0, dot), field = rest.substring(dot + 1);
        if (!token(key, 16, false)) return "bad setting key";
        Setting s = setting(key);
        if (s == null) {
            if (settings.size() >= MAX_SETTINGS) return "too many settings";
            s = new Setting();
            s.key = key;
            settings.addElement(s);
        }
        if (field.equals("values")) s.values = list(value);
        else if (field.equals("default")) s.def = value;
        else if (field.equals("name")) s.names[0] = text(value);
        else if (field.startsWith("name.")) {
            int c = lang(field.substring(5));
            if (c > 0) s.names[c] = text(value);
        } else if (field.equals("labels")) s.labels[0] = texts(value);
        else if (field.startsWith("labels.")) {
            int c = lang(field.substring(7));
            if (c > 0) s.labels[c] = texts(value);
        }
        return null;
    }

    static int lang(String suffix) {
        for (int i = 1; i < LANGS.length; i++) if (LANGS[i].equals(suffix)) return i;
        return -1;
    }

    static boolean contains(String[] list, String v) {
        if (v == null) return false;
        for (int i = 0; i < list.length; i++) if (list[i].equalsIgnoreCase(v)) return true;
        return false;
    }

    static int number(String v) {
        if (v.length() == 0 || v.length() > 3) return -1;
        int n = 0;
        for (int i = 0; i < v.length(); i++) {
            char c = v.charAt(i);
            if (c < '0' || c > '9') return -1;
            n = n * 10 + (c - '0');
        }
        return n;
    }

    /** [a-z0-9-] (wide: also A-Z . _), 0..max characters. */
    static boolean token(String v, int max, boolean wide) {
        if (v == null || v.length() > max) return false;
        for (int i = 0; i < v.length(); i++) {
            char c = v.charAt(i);
            boolean ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-'
                || (wide && ((c >= 'A' && c <= 'Z') || c == '.' || c == '_'));
            if (!ok) return false;
        }
        return true;
    }

    static boolean className(String v) {
        if (v.length() == 0 || v.length() > 128 || v.startsWith("java.") || v.startsWith("local.pcm4.api.")) return false;
        boolean start = true;
        for (int i = 0; i < v.length(); i++) {
            char c = v.charAt(i);
            if (c == '.') {
                if (start) return false;
                start = true;
                continue;
            }
            boolean letter = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c == '$';
            if (!letter && !(c >= '0' && c <= '9' && !start)) return false;
            start = false;
        }
        return !start;
    }

    static String[] list(String v) {
        Vector out = new Vector();
        int at = 0;
        while (at <= v.length()) {
            int end = v.indexOf(',', at);
            if (end < 0) end = v.length();
            String item = v.substring(at, end).trim();
            if (item.length() > 0) out.addElement(item);
            at = end + 1;
        }
        String[] r = new String[out.size()];
        out.copyInto(r);
        return r;
    }

    /** A shown text: at most 40 characters, no control characters. */
    static String text(String v) {
        StringBuffer b = new StringBuffer();
        for (int i = 0; i < v.length() && b.length() < 40; i++) {
            char c = v.charAt(i);
            if (c >= ' ' && c != 0x7F) b.append(c);
        }
        return b.toString();
    }

    static String[] texts(String v) {
        String[] l = list(v);
        for (int i = 0; i < l.length; i++) l[i] = text(l[i]);
        return l;
    }
}
