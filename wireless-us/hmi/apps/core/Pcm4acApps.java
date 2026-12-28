/*
 * PCM4 app framework core. GPL-3.0-only.
 */
package local.pcm4;

import java.util.ArrayList;
import java.util.Hashtable;
import java.util.Vector;

import com.elektrobit.hmi.widgets.core.Widget;
import de.audi.atip.hmi.event.RunnableEvent;

/**
 * The Apps row of the CarPlay settings page (framework/DESIGN.md 10 step 2).
 * The page calls only the static methods here, each inside its own try, so a
 * fault in the app framework never reaches the settings page or the cluster
 * path. One instance per settings panel (Panel.apps), made on the first tap.
 *
 * Rules kept here: nothing before the HMI start-up finished flag; nothing
 * while the kill switch is on; an app runs only when switched on, valid for
 * this family and MU, on the allow list and with enough heap; nothing is
 * started at boot and nothing is saved as a last mode (the app page is part
 * of the CAR screen, which 0.6.6 already keeps out of the last mode).
 */
public final class Pcm4acApps implements Pcm4acAppsRunner.Owner {
    static final int LEVEL = local.pcm4.api.Host.LEVEL;
    private static final long T0 = System.currentTimeMillis();

    final Pcm4acPage.Panel panel;
    final Pcm4acAppsText text;
    final Pcm4acAppsStore store = new Pcm4acAppsStore();
    final Hashtable runners = new Hashtable();
    Pcm4acAppsMenu menu;
    Pcm4acAppsView view;
    /* The app on screen (HMI thread). */
    private Pcm4acAppsRunner showing;
    /* Draw ops waiting for the HMI thread: guarded by this. */
    private final Vector pendingOps = new Vector();
    private String pendingTitle;
    private Pcm4acAppsRunner pendingRunner;
    private boolean drawPosted;
    private String message;

    private Pcm4acApps(Pcm4acPage.Panel panel) {
        this.panel = panel;
        this.text = new Pcm4acAppsText(panel.labels.column);
    }

    /* ---------------- page entry points (HMI thread) ---------------- */

    /** The Apps row subtitle. Reads only the app folder (no app code). */
    static String summary(Pcm4acPage.Panel panel) {
        Pcm4acAppsText t = new Pcm4acAppsText(panel.labels.column);
        if (Pcm4acAppsStore.off()) return t.t("All apps switched off");
        String[] ids = Pcm4acAppsStore.installed();
        if (ids.length == 0) return t.t("No apps installed");
        Pcm4acAppsStore s = panel.apps instanceof Pcm4acApps ? ((Pcm4acApps)panel.apps).store : new Pcm4acAppsStore();
        int on = 0;
        for (int i = 0; i < ids.length; i++) if (s.enabled(ids[i])) on++;
        return t.count("%n installed · %m on", ids.length, on);
    }

    /** The Apps row was selected: the list. */
    static void open(Pcm4acPage.Panel panel) {
        Pcm4acApps apps = panel.apps instanceof Pcm4acApps ? (Pcm4acApps)panel.apps : null;
        if (apps == null) {
            apps = new Pcm4acApps(panel);
            panel.apps = apps;
        }
        apps.showMenu(null);
    }

    /** Back: app page -> list -> settings page. true when consumed. */
    static boolean back(Object apps, boolean release) {
        if (!(apps instanceof Pcm4acApps)) return false;
        Pcm4acApps a = (Pcm4acApps)apps;
        if (a.showing != null) {
            if (release) a.closeApp(true, null);
            return true;
        }
        if (a.menu != null && a.menu.open) {
            if (release) a.closeMenu(true);
            return true;
        }
        return false;
    }

    /** The screen is left: everything closes and every app stops. */
    static void leaving(Object apps) {
        close(apps);
    }

    /** The page is closed: everything closes and every app stops. */
    static void close(Object apps) {
        if (!(apps instanceof Pcm4acApps)) return;
        Pcm4acApps a = (Pcm4acApps)apps;
        a.closeApp(false, null);
        a.closeMenu(false);
        a.stopAll("closed");
    }

    /** true while the list or an app covers the page (the page then ignores touch). */
    static boolean covers(Object apps) {
        if (!(apps instanceof Pcm4acApps)) return false;
        Pcm4acApps a = (Pcm4acApps)apps;
        return a.showing != null || (a.menu != null && a.menu.open);
    }

    /* ---------------- the list ---------------- */

    /** Builds the list new (state may have changed) and shows it with an optional message. */
    void showMenu(String say) {
        Widget root = root(panel);
        if (root == null) return;
        if (say != null) message = say;
        Vector rows = rows();
        Pcm4acAppsMenu next = new Pcm4acAppsMenu(this, text.t("Apps"), rows);
        if (menu != null) {
            menu.close();
            try { root.remove(menu); } catch (Throwable ignored) { }
            menu = null;
        }
        boolean added = false;
        try {
            root.add(next);
            added = true;
            next.init(Pcm4acAppsView.context(root));
        } catch (Throwable failure) {
            if (added) try { root.remove(next); } catch (Throwable ignored) { }
            health("ERROR list " + Pcm4acPage.where(failure));
            return;
        }
        menu = next;
        menu.say(message);
        message = null;
        panel.cockpit(-1);
        panel.looseFocus();
        menu.show(panel.getDDSFocusPriority() + 1);
        panel.redraw(false);
        health("OPEN apps list; apps=" + (rows.size()) + "; " + Pcm4acAppsRunner.heap());
    }

    void closeMenu(boolean focus) {
        if (menu == null || !menu.open) return;
        menu.close();
        Widget root = root(panel);
        try { if (root != null) root.remove(menu); } catch (Throwable ignored) { }
        menu = null;
        if (panel.open) panel.cockpit(Pcm4acSettings.currentProfile());
        if (focus) panel.refocus();
        try { panel.appsLine = summary(panel); panel.refresh(); } catch (Throwable ignored) { }
        panel.redraw(false);
    }

    private Vector rows() {
        Vector rows = new Vector();
        if (!Pcm4acAppsStore.startupFinished()) {
            rows.addElement(new Pcm4acAppsMenu.Item(Pcm4acAppsMenu.NOTE, null, null, text.t("PCM still starting - try again"), false, false));
            return rows;
        }
        boolean off = Pcm4acAppsStore.off();
        if (off) rows.addElement(new Pcm4acAppsMenu.Item(Pcm4acAppsMenu.NOTE, null, null, text.t("All apps switched off"), false, false));
        String[] ids = Pcm4acAppsStore.installed();
        if (ids.length == 0) rows.addElement(new Pcm4acAppsMenu.Item(Pcm4acAppsMenu.NOTE, null, null, text.t("No apps installed"), false, false));
        int column = text.column;
        for (int i = 0; i < ids.length; i++) {
            Pcm4acAppsManifest m = manifest(ids[i]);
            boolean valid = m.error() == null;
            boolean allowed = Pcm4acAppsStore.allowed(ids[i]) != null;
            boolean on = store.enabled(ids[i]);
            String state;
            if (!valid) state = text.t("Not for this unit");
            else if (!allowed) state = text.t("Not allowed - install from the card");
            else if (!on) {
                String why = store.why(ids[i]);
                state = "crash".equals(why) ? text.t("Off after a restart while open")
                    : why != null && !"user".equals(why) ? text.t("Off after two failures") : text.t("Off");
            } else state = text.t("On");
            String name = valid ? m.name(column) : ids[i];
            String version = valid && m.version != null ? " " + m.version : "";
            rows.addElement(new Pcm4acAppsMenu.Item(Pcm4acAppsMenu.APP, ids[i], null,
                shown(name, 40) + version + " · " + state, on && valid && allowed, !off && valid && allowed));
            if (!valid || !allowed) continue;
            for (int k = 0; k < m.settings.size(); k++) {
                Pcm4acAppsManifest.Setting s = (Pcm4acAppsManifest.Setting)m.settings.elementAt(k);
                String v = settingValue(m, s);
                rows.addElement(new Pcm4acAppsMenu.Item(Pcm4acAppsMenu.SETTING, ids[i], s.key,
                    shown(s.name(column), 40) + ": " + shown(s.label(v, column), 40), false, !off));
            }
        }
        return rows;
    }

    String settingValue(Pcm4acAppsManifest m, Pcm4acAppsManifest.Setting s) {
        String v = store.setting(m.id, s.key);
        return v != null && s.index(v) >= 0 ? v : s.def;
    }

    static Pcm4acAppsManifest manifest(String id) {
        return Pcm4acAppsManifest.parse(Pcm4acAppsStore.manifest(id), id, LEVEL, Pcm4acAppsFamily.name(), Pcm4acAppsStore.mu());
    }

    /** A list row: open the app, or step a setting. */
    void selected(Pcm4acAppsMenu.Item item) {
        if (item.kind == Pcm4acAppsMenu.SETTING) {
            Pcm4acAppsManifest m = manifest(item.id);
            Pcm4acAppsManifest.Setting s = m.error() == null ? m.setting(item.key) : null;
            if (s == null) return;
            int at = s.index(settingValue(m, s));
            String next = s.values[(at + 1) % s.values.length];
            store.setSetting(item.id, s.key, next);
            Pcm4acAppsRunner r = (Pcm4acAppsRunner)runners.get(item.id);
            if (r != null && !r.dead()) r.settingChanged(s.key);
            log(item.id, "setting " + s.key.length() + " -> value " + (at + 1) % s.values.length);
            showMenu(null);
            return;
        }
        if (item.kind != Pcm4acAppsMenu.APP) return;
        openApp(item.id);
    }

    /** A row's checkbox: switches the app on or off (an off app stops). */
    void toggle(Pcm4acAppsMenu.Item item) {
        if (item.kind != Pcm4acAppsMenu.APP || item.id == null) return;
        boolean on = !store.enabled(item.id);
        store.setEnabled(item.id, on, "user");
        if (!on) {
            Pcm4acAppsRunner r = (Pcm4acAppsRunner)runners.get(item.id);
            if (r != null) r.stop("off");
        }
        log(item.id, on ? "switched on" : "switched off");
        showMenu(null);
    }

    /* ---------------- an app ---------------- */

    void openApp(String id) {
        if (!Pcm4acAppsStore.startupFinished()) { showMenu(text.t("PCM still starting - try again")); return; }
        if (Pcm4acAppsStore.off()) { showMenu(text.t("All apps switched off")); return; }
        Pcm4acAppsManifest m = manifest(id);
        if (m.error() != null) { log(id, "refused: manifest " + m.error()); showMenu(text.t("Not for this unit")); return; }
        if (Pcm4acAppsStore.allowed(id) == null) { showMenu(text.t("Not allowed - install from the card")); return; }
        if (!store.enabled(id)) { showMenu(text.t("Switch the app on first")); return; }
        Pcm4acAppsRunner r = (Pcm4acAppsRunner)runners.get(id);
        if (r != null && r.dead()) { runners.remove(id); r = null; }
        if (r == null) {
            long free = Pcm4acAppsRunner.headroom();
            if (free < Pcm4acAppsRunner.OPEN_HEADROOM) {
                log(id, "refused: " + Pcm4acAppsRunner.heap());
                showMenu(text.t("Not enough memory"));
                return;
            }
            Object context = null;
            try { context = Widget.framework == null ? null : Widget.framework.getBundleCxt(); } catch (Throwable unknown) { }
            r = new Pcm4acAppsRunner(m, store, this, text.column, Pcm4acAppsFamily.name(), language(text.column), units(), context);
            runners.put(id, r);
        }
        Widget root = root(panel);
        try {
            if (view == null) view = Pcm4acAppsView.build(this, root);
        } catch (Throwable failure) {
            health("ERROR app page " + Pcm4acPage.where(failure));
            showMenu(text.t("App could not be loaded"));
            return;
        }
        if (menu != null) menu.close();
        panel.cockpit(-1);
        panel.looseFocus();
        showing = r;
        view.show(r, text.t("Loading..."));
        setTitle(m.name(text.column));
        if (!r.show()) {
            closeApp(false, text.t("App could not be loaded"));
            return;
        }
        health("OPEN app; " + Pcm4acAppsRunner.heap());
    }

    /** Closes the app page; the list comes back unless the whole page goes. */
    void closeApp(boolean toList, String say) {
        Pcm4acAppsRunner r = showing;
        if (r == null) return;
        showing = null;
        r.hide();
        if (view != null) view.hide();
        try { if (panel.title != null) panel.title.setText(panel.labels.title()); } catch (Throwable ignored) { }
        health("CLOSED app; " + Pcm4acAppsRunner.heap());
        if (toList) showMenu(say);
    }

    void stopAll(String why) {
        Object[] all = runners.values().toArray();
        runners.clear();
        for (int i = 0; i < all.length; i++) {
            try { ((Pcm4acAppsRunner)all[i]).stop(why); } catch (Throwable ignored) { }
        }
    }

    private void setTitle(String title) {
        try {
            if (panel.title != null && title != null) {
                panel.title.setText(shown(title, 40));
                panel.title.setInvalid(true);
            }
        } catch (Throwable ignored) { }
    }

    /* ---------------- from app threads ---------------- */

    public void draw(Pcm4acAppsRunner runner, Vector ops, String title) {
        synchronized (this) {
            if (pendingRunner != runner) {
                pendingOps.removeAllElements();
                pendingTitle = null;
                pendingRunner = runner;
            }
            for (int i = 0; i < ops.size(); i++) pendingOps.addElement(ops.elementAt(i));
            if (title != null) pendingTitle = title;
            if (drawPosted) return;
            drawPosted = true;
        }
        post(new Runnable() {
            public void run() {
                Vector ops;
                String t;
                Pcm4acAppsRunner who;
                synchronized (Pcm4acApps.this) {
                    drawPosted = false;
                    ops = (Vector)pendingOps.clone();
                    pendingOps.removeAllElements();
                    t = pendingTitle;
                    pendingTitle = null;
                    who = pendingRunner;
                }
                if (who == null || who != showing || view == null || who.dead()) return;
                try {
                    view.apply(ops);
                    if (t != null) setTitle(t);
                } catch (Throwable failure) {
                    health("ERROR app draw " + Pcm4acPage.where(failure));
                    who.fail("draw", failure);
                }
            }
        });
    }

    public void ended(final Pcm4acAppsRunner runner, final String why) {
        post(new Runnable() {
            public void run() {
                if (runners.get(runner.id) == runner) runners.remove(runner.id);
                if (showing != runner) return;
                String say = "memory".equals(why) ? text.t("Not enough memory")
                    : "timeout".equals(why) ? text.t("App stopped: not responding")
                    : "load".equals(why) ? text.t("App could not be loaded")
                    : "throw".equals(why) || "draw".equals(why) ? text.t("App stopped: error") : null;
                closeApp(true, say);
            }
        });
    }

    private void post(Runnable r) {
        try {
            if (Widget.hmiService == null) throw new IllegalStateException("HMI dispatcher unavailable");
            Widget.hmiService.getEventDispatcher().postEvent(new RunnableEvent(r));
        } catch (Throwable failure) {
            health("ERROR post " + Pcm4acPage.where(failure));
        }
    }

    /* ---------------- helpers ---------------- */

    /** The screen the settings page is on. */
    static Widget root(Widget w) {
        Widget at = w;
        for (int i = 0; at != null && at.getParent() != null && i < 64; i++) at = at.getParent();
        return at;
    }

    /** Moves w to the end of its parent's children (drawn last, as Pcm4acPage.Popup.topmost). */
    static void topmost(Widget w) {
        Widget parent = w.getParent();
        if (parent == null) return;
        ArrayList children = parent.getChildren();
        if (children.isEmpty() || children.get(children.size() - 1) == w) return;
        if (children.remove(w)) children.add(w);
    }

    static String language(int column) {
        String l = column > 0 && column < Pcm4acAppsManifest.LANGS.length ? Pcm4acAppsManifest.LANGS[column] : "en";
        return l.length() == 0 ? "en" : l;
    }

    static int[] units() {
        int[] u = { local.pcm4.api.Host.METRIC, local.pcm4.api.Host.METRIC, local.pcm4.api.Host.METRIC };
        try { u[0] = de.audi.atip.metrics.Speed.getSystemUnit(); } catch (Throwable unknown) { }
        try { u[1] = de.audi.atip.metrics.Distance.getSystemUnit(); } catch (Throwable unknown) { }
        try { u[2] = de.audi.atip.metrics.Temperature.getSystemUnit(); } catch (Throwable unknown) { }
        return u;
    }

    /** Text for the screen: no control characters, at most max characters. */
    static String shown(String s, int max) {
        if (s == null) return "";
        StringBuffer b = new StringBuffer(Math.min(s.length(), max));
        for (int i = 0; i < s.length() && b.length() < max; i++) {
            char c = s.charAt(i);
            b.append(c < 0x20 && c != '\n' || c == 0x7F ? ' ' : c);
        }
        return b.toString();
    }

    /**
     * Text for the log: printable ASCII only, at most 160 characters, and any
     * run of 12 or more letters and digits that holds a digit (a VIN, serial or
     * MAC without separators) and any xx:xx:xx-style run replaced by "#".
     */
    static String clean(String s) {
        if (s == null) return "";
        StringBuffer b = new StringBuffer();
        for (int i = 0; i < s.length() && b.length() < 400; i++) {
            char c = s.charAt(i);
            b.append(c >= 0x20 && c < 0x7F ? c : '?');
        }
        String a = b.toString();
        StringBuffer out = new StringBuffer();
        int i = 0;
        while (i < a.length()) {
            int j = i;
            boolean digit = false, hexSep = false;
            while (j < a.length()) {
                char c = a.charAt(j);
                if (Character.isLetterOrDigit(c)) { if (Character.isDigit(c)) digit = true; j++; continue; }
                if ((c == ':' || c == '-') && j > i && j + 1 < a.length() && Character.isLetterOrDigit(a.charAt(j + 1))
                    && j - i >= 2) {
                    // Keep scanning a xx:xx:xx run as one token.
                    hexSep = true; j++; continue;
                }
                break;
            }
            if (j == i) { out.append(a.charAt(i)); i++; continue; }
            String token = a.substring(i, j);
            boolean mac = hexSep && token.length() >= 11 && digit;
            out.append(mac || (token.length() >= 12 && digit && !hexSep) ? "#" : token);
            i = j;
        }
        String r = out.toString();
        return r.length() > 160 ? r.substring(0, 160) : r;
    }

    static String stamp(long now) {
        return "t+" + (now - T0) / 1000L;
    }

    static void log(String id, String line) {
        Pcm4acAppsStore.appendLog(stamp(System.currentTimeMillis()) + " core " + (id == null ? "-" : id) + " " + clean(line) + "\n");
    }

    static void health(String value) {
        try {
            Pcm4acAppsStore.write(Pcm4acAppsStore.health(), ("PCM4APPS1\n" + clean(value) + "\nEND1\n").getBytes("US-ASCII"));
        } catch (Throwable ignored) { }
        log(null, value);
    }
}
