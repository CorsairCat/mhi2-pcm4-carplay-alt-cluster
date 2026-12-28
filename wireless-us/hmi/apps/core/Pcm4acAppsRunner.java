/*
 * PCM4 app framework core. GPL-3.0-only.
 */
package local.pcm4;

import java.util.Vector;

import local.pcm4.api.App;
import local.pcm4.api.Host;
import local.pcm4.api.Input;
import local.pcm4.api.Log;
import local.pcm4.api.Settings;
import local.pcm4.api.Storage;
import local.pcm4.api.Surface;
import local.pcm4.api.Vehicle;

/**
 * One loaded Java app: its loader, its own thread for every app call, and a
 * watchdog thread (framework/DESIGN.md 5 and 6).
 *
 *   - Every call into the app runs on the app thread, one at a time, with a
 *     limit (load + start LOAD_MS, the others CALL_MS). The HMI thread only
 *     queues calls and never waits on the app.
 *   - A call that throws, or runs over its limit, stops the app ("throw",
 *     "timeout"); its failure count goes up, and at FAILS_OFF in a row the
 *     app is switched off until switched on again in the list. A session
 *     that ends cleanly sets the count back to 0.
 *   - The heap: the app is not loaded unless the HMI heap has OPEN_HEADROOM
 *     free, and is stopped ("memory", not counted) when it drops below
 *     RUN_FLOOR while loaded. J9 gives no per-app heap figure.
 *   - While shown: open marker for the keeper (a restart while it is open and
 *     not yet SETTLE_MS old switches the app off at the next boot: "crash").
 *   - Not shown for IDLE_MS: stopped and unloaded.
 * A thread stuck inside the app cannot be killed on J9; it is left behind,
 * marked dead, and nothing it does reaches the screen or the files.
 */
final class Pcm4acAppsRunner implements Runnable {
    static long LOAD_MS = 10000L, CALL_MS = 2000L, INPUT_MS = 1000L, SETTLE_MS = 30000L, IDLE_MS = 60000L,
        TICK_MS = 250L;
    static long OPEN_HEADROOM = 8L << 20, RUN_FLOOR = 3L << 20;
    static final int FAILS_OFF = 2, MAX_QUEUE = 32;

    /** Call kinds. */
    static final int LOAD = 0, SHOW = 1, HIDE = 2, STOP = 3, TOUCH = 4, TURN = 5, VEHICLE = 6, SETTING = 7;
    static final String[] CALLS = { "load", "show", "hide", "stop", "touch", "turn", "vehicle", "setting" };

    /** Events to the owner (on any thread; the owner posts to the HMI). */
    interface Owner {
        /** The app stopped while it was loaded (why: throw, timeout, memory, load, idle, stop). */
        void ended(Pcm4acAppsRunner runner, String why);
        /** Changes for the shown page; title null = unchanged. */
        void draw(Pcm4acAppsRunner runner, Vector ops, String title);
    }

    static final class Call {
        final int kind;
        final Object arg;
        final int x, y;
        Call(int kind, Object arg, int x, int y) { this.kind = kind; this.arg = arg; this.x = x; this.y = y; }
    }

    final String id;
    final Pcm4acAppsManifest manifest;
    final Pcm4acAppsStore store;
    final Owner owner;
    final int column;
    final String family, language;
    final int[] units;
    final Object bundleContext;
    final HostImpl host = new HostImpl();

    private final Vector calls = new Vector();
    private Thread thread, watch;
    private Pcm4acAppsLoader loader;
    private App app;
    /* Guarded by this. */
    private boolean dead, loaded, shown, settled, stopping;
    private String why;
    private long callStart, callLimit, shownAt, hiddenAt;
    private int callKind = -1, session;
    private SurfaceImpl surface;

    Pcm4acAppsRunner(Pcm4acAppsManifest manifest, Pcm4acAppsStore store, Owner owner, int column, String family,
                     String language, int[] units, Object bundleContext) {
        this.id = manifest.id;
        this.manifest = manifest;
        this.store = store;
        this.owner = owner;
        this.column = column;
        this.family = family;
        this.language = language;
        this.units = units;
        this.bundleContext = bundleContext;
    }

    /* ---------------- heap ---------------- */

    /** Free heap the HMI could still use: max - (total - free). */
    static long headroom() {
        Runtime r = Runtime.getRuntime();
        long max = r.maxMemory();
        if (max <= 0L || max == Long.MAX_VALUE) max = r.totalMemory();
        return max - (r.totalMemory() - r.freeMemory());
    }

    static String heap() {
        Runtime r = Runtime.getRuntime();
        return "heap max=" + (r.maxMemory() >> 10) + "k total=" + (r.totalMemory() >> 10) + "k free="
            + (r.freeMemory() >> 10) + "k headroom=" + (headroom() >> 10) + "k";
    }

    /* ---------------- from the HMI thread ---------------- */

    synchronized boolean dead() { return dead; }

    synchronized boolean shown() { return shown; }

    synchronized String why() { return why; }

    /** Starts the threads (once) and queues load (once) and show. false when the app is dead. */
    boolean show() {
        synchronized (this) {
            if (dead || stopping) return false;
            if (shown) return true;
            shown = true;
            settled = false;
            shownAt = System.currentTimeMillis();
            session++;
            surface = new SurfaceImpl(session);
            if (!loaded) {
                loaded = true;
                calls.addElement(new Call(LOAD, null, 0, 0));
            }
            calls.addElement(new Call(SHOW, surface, 0, 0));
            notifyAll();
        }
        store.opened(id, System.currentTimeMillis());
        Pcm4acApps.log(id, "show; " + heap());
        start();
        return true;
    }

    /** The page is closed (back or leaving): onHide is queued; the screen does not wait for it. */
    void hide() {
        synchronized (this) {
            if (!shown) return;
            shown = false;
            hiddenAt = System.currentTimeMillis();
            if (surface != null) surface.close();
            if (!dead) {
                calls.addElement(new Call(HIDE, null, 0, 0));
                notifyAll();
            }
        }
        store.closed(id);
    }

    /** Hide (if shown), then stop and unload. */
    void stop(String reason) {
        hide();
        synchronized (this) {
            if (dead || stopping) return;
            stopping = true;
            why = reason;
            calls.addElement(new Call(STOP, null, 0, 0));
            notifyAll();
        }
        start();
    }

    void touch(int action, int x, int y) {
        enqueueInput(new Call(TOUCH, new Integer(action), x, y));
    }

    void turn(int steps) {
        enqueueInput(new Call(TURN, null, steps, 0));
    }

    void settingChanged(String key) {
        enqueueInput(new Call(SETTING, key, 0, 0));
    }

    private void enqueueInput(Call c) {
        synchronized (this) {
            if (dead || !shown || surface == null || calls.size() >= MAX_QUEUE) return;
            if (c.kind != SETTING && surface.input == null) return;
            calls.addElement(c);
            notifyAll();
        }
    }

    private void start() {
        synchronized (this) {
            if (thread != null) return;
            thread = new Thread(this, "pcm4ac-app-" + id);
            thread.setDaemon(true);
            watch = new Thread(new Watchdog(), "pcm4ac-apps-watch");
            watch.setDaemon(true);
        }
        thread.start();
        watch.start();
    }

    /* ---------------- the app thread ---------------- */

    public void run() {
        while (true) {
            Call c;
            synchronized (this) {
                while (calls.isEmpty() && !dead) {
                    try { wait(1000L); } catch (InterruptedException stop) { return; }
                }
                if (dead) return;
                c = (Call)calls.elementAt(0);
                calls.removeElementAt(0);
                callKind = c.kind;
                callStart = System.currentTimeMillis();
                callLimit = c.kind == LOAD ? LOAD_MS : c.kind == TOUCH || c.kind == TURN || c.kind == VEHICLE ? INPUT_MS : CALL_MS;
            }
            try {
                call(c);
            } catch (Throwable failure) {
                fail(c.kind == LOAD ? "load" : "throw", failure);
                return;
            } finally {
                synchronized (this) { callStart = 0L; callKind = -1; }
            }
            if (c.kind == STOP) {
                finish();
                return;
            }
        }
    }

    private void call(Call c) throws Exception {
        switch (c.kind) {
            case LOAD: load(); break;
            case SHOW: {
                SurfaceImpl s = (SurfaceImpl)c.arg;
                if (s.live()) app.onShow(s);
                break;
            }
            case HIDE: {
                boolean clean = app != null;
                if (app != null) app.onHide();
                if (clean && store.fails(id) > 0) store.setFails(id, 0);
                break;
            }
            case STOP: if (app != null) app.stop(); break;
            case TOUCH: {
                Input in = surface == null ? null : surface.input;
                if (in != null) in.touch(((Integer)c.arg).intValue(), c.x, c.y);
                break;
            }
            case TURN: {
                Input in = surface == null ? null : surface.input;
                if (in != null) in.turn(c.x);
                break;
            }
            case VEHICLE: {
                Vehicle.Listener l = host.vehicleListener;
                if (l != null) l.changed();
                break;
            }
            case SETTING: {
                Settings.Listener l = host.settingsListener;
                if (l != null) l.changed((String)c.arg);
                break;
            }
        }
    }

    /** Reads app.jar, checks it against the allow list, defines the loader, creates and starts the app. */
    private void load() throws Exception {
        String expected = Pcm4acAppsStore.allowed(id);
        if (expected == null) throw new SecurityException("not in allowed.list");
        String path = Pcm4acAppsStore.apps() + "/" + id + "/app.jar";
        byte[] jar = Pcm4acAppsStore.readBytes(path, Pcm4acAppsStore.MAX_JAR + 1);
        if (jar == null || jar.length > Pcm4acAppsStore.MAX_JAR) throw new SecurityException("app.jar missing or too big");
        if (!Pcm4acAppsSha256.hex(jar, jar.length).equals(expected)) throw new SecurityException("app.jar differs from allowed.list");
        loader = new Pcm4acAppsLoader(jar);
        Class entry = loader.loadClass(manifest.entry);
        Object made = entry.newInstance();
        if (!(made instanceof App)) throw new ClassCastException("entry is not a local.pcm4.api.App");
        app = (App)made;
        Pcm4acApps.log(id, "loaded " + jar.length + " bytes; " + heap());
        app.start(host);
    }

    /** STOP returned: unloaded. */
    private void finish() {
        String reason;
        synchronized (this) {
            dead = true;
            reason = why == null ? "stop" : why;
            calls.removeAllElements();
            notifyAll();
        }
        host.unbind();
        if (loader != null) loader.drop();
        loader = null;
        app = null;
        Pcm4acApps.log(id, "stopped (" + reason + "); " + heap());
        owner.ended(this, reason);
    }

    /** A failed call or a watchdog stop; counted unless why is "memory". */
    void fail(String reason, Throwable failure) {
        Thread stuck;
        synchronized (this) {
            if (dead) return;
            dead = true;
            why = reason;
            calls.removeAllElements();
            if (surface != null) surface.close();
            shown = false;
            stuck = thread;
            notifyAll();
        }
        boolean counted = !"memory".equals(reason);
        int n = counted ? store.fails(id) + 1 : store.fails(id);
        if (counted) store.setFails(id, n);
        if (counted && n >= FAILS_OFF) store.setEnabled(id, false, reason);
        store.closed(id);
        host.unbind();
        Pcm4acApps.log(id, "FAILED " + reason + (failure == null ? "" : " " + failure.getClass().getName())
            + " during " + (callKindName()) + "; fails=" + n + (counted && n >= FAILS_OFF ? "; switched off" : "") + "; " + heap());
        if (stuck != null && stuck != Thread.currentThread()) {
            try { stuck.interrupt(); } catch (Throwable ignored) { }
        }
        // The loader stays with a thread that may still run inside the app; it is dropped with it.
        app = null;
        owner.ended(this, reason);
    }

    private synchronized String callKindName() {
        return callKind >= 0 && callKind < CALLS.length ? CALLS[callKind] : "-";
    }

    /* ---------------- watchdog ---------------- */

    final class Watchdog implements Runnable {
        public void run() {
            Pcm4acAppsVehicle.Snapshot last = null;
            long nextVehicle = 0L, nextHeap = 0L;
            boolean bound = false;
            while (true) {
                try { Thread.sleep(TICK_MS); } catch (InterruptedException stop) { return; }
                long now = System.currentTimeMillis();
                boolean isShown, overdue, settle, idle;
                synchronized (Pcm4acAppsRunner.this) {
                    if (dead) break;
                    overdue = callStart > 0L && now - callStart > callLimit;
                    isShown = shown;
                    settle = shown && !settled && now - shownAt >= SETTLE_MS;
                    if (settle) settled = true;
                    idle = !shown && !stopping && loaded && hiddenAt > 0L && now - hiddenAt >= IDLE_MS;
                }
                host.flushLog();
                if (overdue) { fail("timeout", null); break; }
                if (settle) store.settled(id, now);
                if (idle) stop("idle");
                if (now >= nextHeap) {
                    nextHeap = now + 1000L;
                    if (headroom() < RUN_FLOOR) { fail("memory", null); break; }
                }
                // Vehicle values: only while shown, only for an app that needs them.
                if (isShown && manifest.needs("vehicle")) {
                    if (!bound) {
                        bound = true;
                        Pcm4acApps.log(id, host.vehicle.bind(bundleContext));
                    }
                    Vehicle.Listener l = host.vehicleListener;
                    if (now >= nextVehicle) {
                        nextVehicle = now + host.vehiclePeriod;
                        Pcm4acAppsVehicle.Snapshot s = host.vehicle.read(now);
                        host.current = s;
                        if (l != null && !s.same(last)) {
                            last = s;
                            queueVehicle();
                        }
                    }
                } else if (bound) {
                    bound = false;
                    last = null;
                    host.unbind();
                }
            }
            host.flushLog();
            host.unbind();
        }
    }

    private void queueVehicle() {
        synchronized (this) {
            if (dead || !shown || calls.size() >= MAX_QUEUE) return;
            for (int i = 0; i < calls.size(); i++) if (((Call)calls.elementAt(i)).kind == VEHICLE) return;
            calls.addElement(new Call(VEHICLE, null, 0, 0));
            notifyAll();
        }
    }

    /* ---------------- Host ---------------- */

    final class HostImpl implements Host, Log, Storage, Settings, Vehicle {
        final Pcm4acAppsVehicle vehicle = new Pcm4acAppsVehicle();
        volatile Pcm4acAppsVehicle.Snapshot current;
        volatile Vehicle.Listener vehicleListener;
        volatile Settings.Listener settingsListener;
        volatile long vehiclePeriod = 250L;
        private final StringBuffer pending = new StringBuffer();
        private long windowStart;
        private int windowLines;

        public int level() { return Pcm4acApps.LEVEL; }

        public boolean has(String part) {
            if (Host.VEHICLE.equals(part)) return manifest.needs("vehicle");
            if (Host.STORAGE.equals(part)) return manifest.needs("storage");
            return Host.LOG.equals(part) || Host.SETTINGS.equals(part) || Host.SURFACE.equals(part)
                || Host.TOUCH.equals(part) || Host.UNITS.equals(part);
        }

        public String appId() { return id; }

        public String language() { return language; }

        public int units(int kind) {
            return kind >= 0 && kind < units.length && units[kind] == Host.IMPERIAL ? Host.IMPERIAL : Host.METRIC;
        }

        public Vehicle vehicle() {
            if (!manifest.needs("vehicle")) throw new UnsupportedOperationException("needs=vehicle");
            return this;
        }

        public Log log() { return this; }

        public Storage storage() {
            if (!manifest.needs("storage")) throw new UnsupportedOperationException("needs=storage");
            return this;
        }

        public Settings settings() { return this; }

        /* Log */
        public void log(int level, String text) {
            String line = Pcm4acApps.clean(text);
            long now = System.currentTimeMillis();
            synchronized (pending) {
                if (now - windowStart > 10000L) { windowStart = now; windowLines = 0; }
                if (++windowLines > 20 || pending.length() > 4096) return;
                pending.append(Pcm4acApps.stamp(now)).append(" app ").append(id).append(' ')
                    .append(level == Log.ERROR ? "E " : level == Log.WARN ? "W " : "I ").append(line).append('\n');
            }
        }

        void flushLog() {
            String text;
            synchronized (pending) {
                if (pending.length() == 0) return;
                text = pending.toString();
                pending.setLength(0);
            }
            Pcm4acAppsStore.appendLog(text);
        }

        /* Storage */
        public byte[] read(String name) { return alive() ? store.readData(id, name) : null; }

        public boolean write(String name, byte[] data) { return alive() && store.writeData(id, name, data); }

        public boolean delete(String name) { return alive() && store.deleteData(id, name); }

        /* Settings */
        public String get(String key) {
            Pcm4acAppsManifest.Setting s = manifest.setting(key);
            if (s == null) return null;
            String v = store.setting(id, key);
            return v != null && s.index(v) >= 0 ? v : s.def;
        }

        public void listen(Settings.Listener listener) { settingsListener = listener; }

        /* Vehicle */
        public boolean valid(int signal) {
            Pcm4acAppsVehicle.Snapshot s = snapshot();
            return signal >= 0 && signal < Vehicle.COUNT && s.ok[signal];
        }

        public float get(int signal) {
            Pcm4acAppsVehicle.Snapshot s = snapshot();
            return signal >= 0 && signal < Vehicle.COUNT && s.ok[signal] ? s.v[signal] : Float.NaN;
        }

        public void listen(Vehicle.Listener listener, int hz) {
            int h = hz < 1 ? 1 : hz > 4 ? 4 : hz;
            vehiclePeriod = 1000L / h;
            vehicleListener = listener;
        }

        private Pcm4acAppsVehicle.Snapshot snapshot() {
            Pcm4acAppsVehicle.Snapshot s = current;
            if (s == null) {
                s = vehicle.read(System.currentTimeMillis());
                current = s;
            }
            return s;
        }

        void unbind() {
            try { vehicle.unbind(); } catch (Throwable ignored) { }
            current = null;
        }

        private boolean alive() {
            synchronized (Pcm4acAppsRunner.this) { return !dead; }
        }
    }

    /* ---------------- Surface ---------------- */

    /** Ops for the view; built on app threads, drawn by the owner on the HMI thread. */
    static final class Op {
        static final int TEXT = 0, PICTURE = 1, SET_TEXT = 2, SET_COLOR = 3, SET_PICTURE = 4, VISIBLE = 5;
        final int kind, item, x, y, w, h, size, align, color;
        final String text;
        final boolean on;
        Op(int kind, int item, int x, int y, int w, int h, int size, int align, int color, String text, boolean on) {
            this.kind = kind; this.item = item; this.x = x; this.y = y; this.w = w; this.h = h;
            this.size = size; this.align = align; this.color = color; this.text = text; this.on = on;
        }
    }

    static final int MAX_ITEMS = 200, MAX_PICTURES = 32, MAX_PNG = 262144, MAX_TEXT = 200;

    final class SurfaceImpl implements Surface {
        final int session;
        volatile Input input;
        private Vector ops = new Vector();
        private int items, pictures, version;
        private boolean[] isText = new boolean[MAX_ITEMS];
        private String title;
        private boolean titleSet, open = true;

        SurfaceImpl(int session) { this.session = session; }

        synchronized boolean live() { return open; }

        synchronized void close() { open = false; ops.removeAllElements(); input = null; }

        private void check(int id, boolean text) {
            if (id < 0 || id >= items) throw new IllegalArgumentException("no item " + id);
            if (isText[id] != text) throw new IllegalArgumentException("item " + id + (text ? " is a picture" : " is a text"));
        }

        private int box(int v, int low, int high) { return v < low ? low : v > high ? high : v; }

        public synchronized int addText(int x, int y, int w, int h, int size, int align, int color, String text) {
            if (!open) return -1;
            if (items >= MAX_ITEMS) throw new IllegalStateException("too many items");
            int id = items++;
            isText[id] = true;
            ops.addElement(new Op(Op.TEXT, id, box(x, -800, 800), box(y, -410, 410), box(w, 1, 800), box(h, 1, 410),
                box(size, SMALL, LARGE), box(align, LEFT, RIGHT), color, Pcm4acApps.shown(text, MAX_TEXT), true));
            return id;
        }

        public int addPicture(int x, int y, int w, int h, byte[] png) {
            String path = picture(png);
            synchronized (this) {
                if (!open) return -1;
                if (items >= MAX_ITEMS) throw new IllegalStateException("too many items");
                if (pictures >= MAX_PICTURES) throw new IllegalStateException("too many pictures");
                pictures++;
                int id = items++;
                ops.addElement(new Op(Op.PICTURE, id, box(x, -800, 800), box(y, -410, 410), box(w, 1, 800), box(h, 1, 410),
                    0, 0, 0, path, true));
                return id;
            }
        }

        public synchronized void setText(int id, String text) {
            if (!open) return;
            check(id, true);
            ops.addElement(new Op(Op.SET_TEXT, id, 0, 0, 0, 0, 0, 0, 0, Pcm4acApps.shown(text, MAX_TEXT), true));
        }

        public synchronized void setColor(int id, int color) {
            if (!open) return;
            check(id, true);
            ops.addElement(new Op(Op.SET_COLOR, id, 0, 0, 0, 0, 0, 0, color, null, true));
        }

        public void setPicture(int id, byte[] png) {
            synchronized (this) { if (!open) return; check(id, false); }
            String path = picture(png);
            synchronized (this) {
                if (!open) return;
                ops.addElement(new Op(Op.SET_PICTURE, id, 0, 0, 0, 0, 0, 0, 0, path, true));
            }
        }

        public synchronized void setVisible(int id, boolean visible) {
            if (!open) return;
            if (id < 0 || id >= items) throw new IllegalArgumentException("no item " + id);
            ops.addElement(new Op(Op.VISIBLE, id, 0, 0, 0, 0, 0, 0, 0, null, visible));
        }

        public synchronized void setTitle(String t) {
            title = t == null ? null : Pcm4acApps.shown(t, 40);
            titleSet = true;
        }

        public void commit() {
            Vector out;
            String t;
            boolean withTitle;
            synchronized (this) {
                if (!open) return;
                if (ops.size() > 4 * MAX_ITEMS) throw new IllegalStateException("too many changes before commit");
                out = ops;
                ops = new Vector();
                t = title;
                withTitle = titleSet;
                titleSet = false;
            }
            if (out.isEmpty() && !withTitle) return;
            owner.draw(Pcm4acAppsRunner.this, out, withTitle ? (t == null ? manifest.name(column) : t) : null);
        }

        public void setInput(Input in) { input = in; }

        /** Writes a PNG for this app to /tmp (app thread); its path. */
        private String picture(byte[] png) {
            if (png == null || png.length < 8 || png.length > MAX_PNG || (png[0] & 0xFF) != 0x89 || png[1] != 'P'
                || png[2] != 'N' || png[3] != 'G') throw new IllegalArgumentException("not a PNG of at most " + MAX_PNG + " bytes");
            int n;
            synchronized (this) { n = ++version; }
            String dir = Pcm4acAppsStore.pictures();
            java.io.File d = new java.io.File(dir);
            if (!d.isDirectory()) d.mkdirs();
            String path = dir + "/" + id + "-" + session + "-" + n + ".png";
            try {
                Pcm4acAppsStore.write(path, png);
            } catch (java.io.IOException failed) {
                throw new IllegalStateException("picture not written");
            }
            return path;
        }
    }
}
