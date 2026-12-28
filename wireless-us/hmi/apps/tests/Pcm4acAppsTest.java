/*
 * Host test of the app framework core (0.8.0). GPL-3.0-only.
 */
package local.pcm4;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.security.MessageDigest;
import java.util.Vector;
import java.util.zip.ZipEntry;
import java.util.zip.ZipOutputStream;

import com.elektrobit.hmi.widgets.core.*;
import de.audi.atip.hmi.event.GestureEvent;
import de.audi.atip.hmi.event.KeyEvent;

/**
 * java -Xverify:all local.pcm4.Pcm4acAppsTest SCRATCH TESTAPP_CLASSES
 *   SCRATCH          a directory that must not exist (persist and tmp roots)
 *   TESTAPP_CLASSES  compiled local/pcm4/testapp classes (NOT on the classpath)
 * On the widget stubs of make_stubs.py (logic only; OEM rendering untested).
 */
public final class Pcm4acAppsTest {
    static int checks;

    static void check(boolean ok, String what) {
        checks++;
        if (!ok) throw new AssertionError(what);
    }

    static String read(String path) {
        String s = Pcm4acAppsStore.readText(path, 65536);
        return s == null ? "" : s;
    }

    static void put(String path, String text) throws Exception {
        new File(path).getParentFile().mkdirs();
        Pcm4acAppsStore.write(path, text.getBytes("UTF-8"));
    }

    static void put(String path, byte[] data) throws Exception {
        new File(path).getParentFile().mkdirs();
        Pcm4acAppsStore.write(path, data);
    }

    static String sha(byte[] b) throws Exception {
        byte[] d = MessageDigest.getInstance("SHA-256").digest(b);
        StringBuffer s = new StringBuffer();
        for (int i = 0; i < d.length; i++) s.append(Integer.toHexString(256 + (d[i] & 0xFF)).substring(1));
        return s.toString();
    }

    static byte[] jar(File classes) throws Exception {
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        ZipOutputStream z = new ZipOutputStream(out);
        File dir = new File(classes, "local/pcm4/testapp");
        String[] names = dir.list();
        check(names != null && names.length > 0, "test app classes in " + dir);
        for (int i = 0; i < names.length; i++) {
            z.putNextEntry(new ZipEntry("local/pcm4/testapp/" + names[i]));
            FileInputStream in = new FileInputStream(new File(dir, names[i]));
            byte[] b = new byte[4096];
            int n;
            while ((n = in.read(b)) > 0) z.write(b, 0, n);
            in.close();
            z.closeEntry();
        }
        z.putNextEntry(new ZipEntry("art/x.txt"));
        z.write("resource".getBytes("US-ASCII"));
        z.closeEntry();
        z.close();
        return out.toByteArray();
    }

    static final String PROBE = "id=probe\nname=Probe\nname.de=Sonde\nversion=1.0.0\napi=1\ntype=java\n"
        + "entry=local.pcm4.testapp.Probe\nneeds=vehicle,storage,settings,log,surface\n"
        + "setting.mode.values=good,throw,sleep\nsetting.mode.name=Mode\n";

    /** Queued HMI events, run by pump() (the HMI thread of the test). */
    static final Vector events = new Vector();

    static void pump(long ms) throws Exception {
        long end = System.currentTimeMillis() + ms;
        do {
            while (true) {
                de.audi.atip.hmi.event.ATIPEvent e;
                synchronized (events) {
                    if (events.isEmpty()) break;
                    e = (de.audi.atip.hmi.event.ATIPEvent)events.remove(0);
                }
                e.dispatch();
            }
            Thread.sleep(20L);
        } while (System.currentTimeMillis() < end);
    }

    /** Pumps until cond holds (at most ms). */
    interface Cond { boolean ok(); }

    static boolean await(Cond c, long ms) throws Exception {
        long end = System.currentTimeMillis() + ms;
        while (System.currentTimeMillis() < end) {
            pump(0L);
            if (c.ok()) return true;
            Thread.sleep(20L);
        }
        pump(0L);
        return c.ok();
    }

    static Widget named(Widget root, String name) { return Pcm4acPage.find(root, name); }

    static Label labelWith(Widget root, String prefix) {
        Vector all = new Vector();
        all.addElement(root);
        for (int i = 0; i < all.size(); i++) {
            Widget w = (Widget)all.elementAt(i);
            if (w instanceof Label && ((Label)w).getText() != null && ((Label)w).getText().startsWith(prefix)) return (Label)w;
            for (int k = 0; k < w.getChildren().size(); k++) all.addElement(w.getChildren().get(k));
        }
        return null;
    }

    public static void main(String[] args) throws Exception {
        File scratch = new File(args[0]);
        check(!scratch.exists(), "scratch must not exist");
        File classes = new File(args[1]);
        Pcm4acAppsStore.persist = new File(scratch, "persist").getPath();
        Pcm4acAppsStore.tmp = new File(scratch, "tmp").getPath();
        new File(Pcm4acAppsStore.persist).mkdirs();
        new File(Pcm4acAppsStore.tmp).mkdirs();

        /* ---- SHA-256 against the JDK ---- */
        byte[] sample = new byte[1000];
        for (int i = 0; i < sample.length; i++) sample[i] = (byte)(i * 31 + 7);
        for (int n = 0; n <= 130; n += 13)
            check(Pcm4acAppsSha256.hex(sample, n).equals(sha(trim(sample, n))), "sha256 of " + n + " bytes");
        check(Pcm4acAppsSha256.hex(sample, 1000).equals(sha(sample)), "sha256 of 1000 bytes");

        /* ---- manifest ---- */
        Pcm4acAppsManifest m = Pcm4acAppsManifest.parse(PROBE.getBytes("UTF-8"), "probe", 1, "us", "MU1476");
        check(m.error() == null && m.needs("vehicle") && m.name(1).equals("Sonde") && m.name(5).equals("Probe"), "manifest ok " + m.error());
        Pcm4acAppsManifest.Setting mode = m.setting("mode");
        check(mode != null && mode.def.equals("good") && mode.values.length == 3 && mode.label("throw", 0).equals("throw"), "setting");
        check(Pcm4acAppsManifest.parse(PROBE.getBytes("UTF-8"), "other", 1, "us", null).error().equals("id is not the folder name"), "folder");
        check(Pcm4acAppsManifest.parse((PROBE + "api=2\n").getBytes("UTF-8"), "probe", 1, "us", null).error().equals("api 2"), "api level");
        check(Pcm4acAppsManifest.parse((PROBE + "type=native\n").getBytes("UTF-8"), "probe", 1, "us", null).error().equals("native apps not supported"), "native");
        check(Pcm4acAppsManifest.parse((PROBE + "entry=java.lang.Runtime\n").getBytes("UTF-8"), "probe", 1, "us", null).error().equals("bad entry"), "entry java.*");
        check(Pcm4acAppsManifest.parse((PROBE + "entry=local.pcm4.api.Host\n").getBytes("UTF-8"), "probe", 1, "us", null).error().equals("bad entry"), "entry api");
        check(Pcm4acAppsManifest.parse((PROBE + "families=cn\n").getBytes("UTF-8"), "probe", 1, "us", null).error().equals("not for this family"), "family");
        check(Pcm4acAppsManifest.parse((PROBE + "mus=MU0815\n").getBytes("UTF-8"), "probe", 1, "us", "MU1476").error().equals("not for this MU"), "mu");
        check(Pcm4acAppsManifest.parse((PROBE + "needs=radio\n").getBytes("UTF-8"), "probe", 1, "us", null).error().equals("needs radio"), "needs");
        check(Pcm4acAppsManifest.parse(new byte[5000], "probe", 1, "us", null).error().equals("app.properties too big"), "size");
        check(Pcm4acAppsManifest.parse(null, "probe", 1, "us", null).error().equals("no app.properties"), "missing");
        File carapp = new File(args.length > 2 ? args[2] : "", "app.properties");
        if (args.length > 2) {
            byte[] c = Pcm4acAppsStore.readBytes(carapp.getPath(), 8192);
            Pcm4acAppsManifest cm = Pcm4acAppsManifest.parse(c, "carapp", 1, "cn", "MU0815");
            check(cm.error() == null && cm.setting("units").labels[5].length == 3 && cm.name(8).length() > 0, "car app manifest " + cm.error());
        }

        /* ---- log filter ---- */
        String cleaned = Pcm4acApps.clean("vin WP0ZZZ95ZKLB12345 mac 00:11:22:33:aa:bb ok 1234 \u00e9\u0001");
        check(cleaned.indexOf("WP0ZZZ") < 0 && cleaned.indexOf("00:11") < 0 && cleaned.indexOf("ok 1234") >= 0
            && cleaned.indexOf('\u00e9') < 0, "clean " + cleaned);
        check(Pcm4acApps.clean(longText(500)).length() == 160, "clean length");
        check(Pcm4acApps.shown("a\u0001b\u00e9", 3).equals("a b"), "shown");
        check(new Pcm4acAppsText(5).count("%n installed · %m on", 2, 1).equals("已安装 2 个 · 已开启 1 个"), "text count");

        /* ---- loader isolation ---- */
        byte[] jar = jar(classes);
        Pcm4acAppsLoader loader = new Pcm4acAppsLoader(jar);
        Class probe = loader.loadClass("local.pcm4.testapp.Probe");
        check(probe.getClassLoader() == loader, "app class from the app loader");
        check(loader.loadClass("local.pcm4.api.Host") == local.pcm4.api.Host.class, "api shared");
        try { loader.loadClass("local.pcm4.Pcm4acApps"); check(false, "core visible to the app"); }
        catch (ClassNotFoundException expected) { checks++; }
        check(loader.getResourceAsStream("/art/x.txt") != null && loader.getResource("art/x.txt") == null, "resources");
        try { new Pcm4acAppsLoader(new byte[] { 'P', 'K', 3, 4, 0, 0 }); checks++; }
        catch (Exception bad) { checks++; }

        /* ---- install a fake app ---- */
        String apps = Pcm4acAppsStore.apps();
        put(apps + "/probe/app.properties", PROBE);
        put(apps + "/probe/app.jar", jar);
        put(apps + "/bad/app.properties", "id=bad\n");
        put(apps + "/state/x.conf", "enabled=1\n");
        String[] ids = Pcm4acAppsStore.installed();
        check(ids.length == 2 && ids[0].equals("bad") && ids[1].equals("probe"), "installed " + ids.length);
        check(Pcm4acAppsStore.allowed("probe") == null, "not allowed yet");
        put(apps + "/allowed.list", sha(jar) + " probe\n");
        check(sha(jar).equals(Pcm4acAppsStore.allowed("probe")), "allowed");
        put(Pcm4acAppsStore.tmp + "/region.conf", "mu=MU1476\n");
        check("MU1476".equals(Pcm4acAppsStore.mu()), "mu from region.conf");

        /* ---- store: requests ---- */
        Pcm4acAppsStore store = new Pcm4acAppsStore();
        check(!store.enabled("probe"), "apps install off");
        store.setEnabled("probe", true, "user");
        store.setSetting("probe", "mode", "throw");
        check(store.enabled("probe") && "throw".equals(store.setting("probe", "mode")), "this boot's view");
        String req = read(Pcm4acAppsStore.request());
        check(req.endsWith("end\n") && req.indexOf("enabled probe 1 user\n") >= 0 && req.indexOf("fails probe 0\n") >= 0
            && req.indexOf("set probe mode throw\n") >= 0, "request file " + req);
        store.setSetting("probe", "mode", "good");
        req = read(Pcm4acAppsStore.request());
        check(req.indexOf("set probe mode throw") < 0 && req.indexOf("set probe mode good") >= 0, "a key once");
        for (int i = 0; i < 200; i++) store.setSetting("probe", "k" + i, "v");
        req = read(Pcm4acAppsStore.request());
        check(req.length() < Pcm4acAppsStore.MAX_REQUEST && req.endsWith("end\n"), "request capped " + req.length());
        check(store.writeData("probe", "a", new byte[10]) && store.readData("probe", "a").length == 10, "storage ram");
        check(!store.writeData("probe", "../x", new byte[1]) && !store.writeData("probe", "A", new byte[1]), "storage names");
        check(!store.writeData("probe", "big", new byte[local.pcm4.api.Storage.MAX_FILE + 1]), "storage file cap");
        check(store.deleteData("probe", "a") && store.readData("probe", "a") == null, "storage delete");
        put(Pcm4acAppsStore.data() + "/probe/old", "x");
        check(store.readData("probe", "old") != null, "storage persisted file");

        /* ---- the HMI: a CAR screen with the settings page ---- */
        Widget.hmiService = new de.audi.atip.hmi.HMIService() {
            public de.audi.atip.hmi.event.EventDispatcher getEventDispatcher() {
                return new de.audi.atip.hmi.event.EventDispatcher() {
                    public de.esolutions.fw.util.commons.job.Job postEvent(de.audi.atip.hmi.event.ATIPEvent e) {
                        synchronized (events) { events.addElement(e); }
                        return null;
                    }
                };
            }
        };
        ScreenWidget root = new ScreenWidget();
        Label title = new Label(70, 7, 710, 35);
        title.setRenderer(new com.elektrobit.hmi.widgets.core.renderer.LabelRenderer(title));
        title.setText("Car settings");
        root.add(title);
        ListMenu stockList = new ListMenu(319, 50, 481, 360);
        root.add(stockList);
        Pcm4acPage.Panel panel = new Pcm4acPage.Panel(stockList, title);
        root.add(panel);
        root.add(panel.popup);
        root.connectScreen();

        // Before the start-up flag: the list says so and opens nothing.
        panel.show();
        check(panel.rows[Pcm4acPage.APPS].line1.getText().equals("2 installed · 0 on"), "row " + panel.rows[Pcm4acPage.APPS].line1.getText());
        store = null;
        Pcm4acApps.open(panel);
        Pcm4acApps a = (Pcm4acApps)panel.apps;
        check(a != null && a.menu != null && a.menu.open && Pcm4acApps.covers(panel.apps), "list open");
        check(a.menu.items.length == 1 && a.menu.items[0].kind == Pcm4acAppsMenu.NOTE, "starting note");
        check(root.getChildren().get(root.getChildren().size() - 1) == a.menu && a.menu.isInited(), "list topmost and inited");
        // The page ignores touch while the list covers it.
        GestureEvent g = new GestureEvent();
        panel.touchScreenReleased(g, 10, 10);
        check(!g.isConsumed(), "page ignores touch under the list");
        a.openApp("probe");
        check(a.view == null, "no app before the start-up flag");
        put(Pcm4acAppsStore.startupFlag(), "");
        a.showMenu(null);
        check(a.menu.items.length == 3, "rows: bad, probe, its setting " + a.menu.items.length);
        Pcm4acAppsMenu.Item bad = a.menu.items[0], app = a.menu.items[1], setting = a.menu.items[2];
        check(bad.kind == Pcm4acAppsMenu.APP && !bad.live && bad.text.indexOf("Not for this unit") >= 0, "bad app row " + bad.text);
        check(app.live && !app.checked && app.text.startsWith("Probe 1.0.0 · Off"), "probe row " + app.text);
        check(setting.kind == Pcm4acAppsMenu.SETTING && setting.text.equals("Mode: good"), "setting row " + setting.text);
        a.selected(app);
        check(a.view == null && a.menu.status.getText().equals("Switch the app on first"), "off app does not open");
        a.toggle(a.menu.items[1]);
        check(a.store.enabled("probe") && a.menu.items[1].checked, "switched on");
        check(read(Pcm4acAppsStore.request()).indexOf("enabled probe 1 user") >= 0, "on request");

        // Not on the allow list: refused.
        put(apps + "/allowed.list", "");
        a.showMenu(null);
        check(!a.menu.items[1].live && a.menu.items[1].text.indexOf("Not allowed") >= 0, "allow list row");
        put(apps + "/allowed.list", "0000000000000000000000000000000000000000000000000000000000000000 probe\n");
        a.openApp("probe");
        check(await(new Cond() { public boolean ok() { return a2(panel).menu != null && a2(panel).menu.open; } }, 3000L), "wrong hash back to list");
        check(a.store.fails("probe") == 1 && a.store.enabled("probe"), "a load failure counts once " + a.store.fails("probe"));
        put(apps + "/allowed.list", sha(jar) + " probe\n");

        // Open: loading note, then the app's items, its title, touch.
        a.openApp("probe");
        check(a.view != null && a.view.open && Pcm4acApps.covers(panel.apps) && !a.menu.open, "app page open");
        check(root.getChildren().get(root.getChildren().size() - 1) == a.view, "app page topmost");
        check(await(new Cond() { public boolean ok() { return labelWith(a2(panel).view, "hello") != null; } }, 5000L), "app drew its text");
        check(labelWith(a.view, "hello ") != null, "control character shown as a space");
        check(title.getText().equals("Probe"), "title " + title.getText());
        check(a.view.note.getText().equals(""), "loading note gone");
        a.view.touchScreenPressed(new GestureEvent(), 300, 300);
        a.view.touchScreenReleased(new GestureEvent(), 300, 300);
        check(await(new Cond() { public boolean ok() { return labelWith(a2(panel).view, "touch 1 300,300") != null; } }, 3000L), "touch reached the app");
        check(read(Pcm4acAppsStore.request()).indexOf("open probe ") >= 0, "open marker requested");
        await(new Cond() { public boolean ok() { return read(Pcm4acAppsStore.log()).indexOf("isolated") >= 0; } }, 2000L);
        String log = read(Pcm4acAppsStore.log());
        check(log.indexOf("isolated level 1") >= 0 && log.indexOf("WP0ZZZ") < 0 && log.indexOf("00:11:22") < 0, "app log " + log);
        // Vehicle values through the demo file.
        put(Pcm4acAppsStore.tmp + "/demo", "");
        Pcm4acAppsVehicle.demoPath = Pcm4acAppsStore.tmp + "/demo";
        put(Pcm4acAppsVehicle.demoPath, "speed=88\n");
        check(await(new Cond() { public boolean ok() { return labelWith(a2(panel).view, "speed 88") != null; } }, 3000L), "vehicle listener");
        new File(Pcm4acAppsVehicle.demoPath).delete();
        // Back: app -> list -> page.
        KeyEvent back = new KeyEvent(15);
        check(Pcm4acPage.back(root, back, true) && a.view != null && !a.view.open && a.menu.open, "back closes the app");
        check(title.getText().equals("CarPlay settings"), "page title back " + title.getText());
        check(read(Pcm4acAppsStore.request()).indexOf("closed probe") >= 0 && read(Pcm4acAppsStore.request()).indexOf("open probe") < 0, "closed marker");
        check(await(new Cond() { public boolean ok() { return a2(panel).store.fails("probe") == 0; } }, 3000L), "clean session resets fails");
        check(Pcm4acPage.back(root, new KeyEvent(15), true) && a.menu == null && !Pcm4acApps.covers(panel.apps) && panel.open, "back closes the list");
        check(panel.rows[Pcm4acPage.APPS].line1.getText().equals("2 installed · 1 on"), "row after " + panel.rows[Pcm4acPage.APPS].line1.getText());

        // Re-open uses the loaded app (no second load), then idle stop.
        Pcm4acApps.open(panel);
        a.openApp("probe");
        check(await(new Cond() { public boolean ok() { return labelWith(a2(panel).view, "hello") != null; } }, 3000L), "second show");
        Pcm4acAppsRunner r = (Pcm4acAppsRunner)a.runners.get("probe");
        Pcm4acAppsRunner.IDLE_MS = 300L;
        Pcm4acPage.back(root, new KeyEvent(15), true);
        check(await(new Cond() { public boolean ok() { return a2(panel).runners.get("probe") == null; } }, 3000L) && r.dead(), "idle stop");
        check("idle".equals(r.why()), "idle why " + r.why());
        Pcm4acAppsRunner.IDLE_MS = 60000L;

        // A throwing app: counted, back to the list with a message; twice: off.
        a.store.setSetting("probe", "mode", "throw");
        a.openApp("probe");
        check(await(new Cond() { public boolean ok() { return a2(panel).menu != null && a2(panel).menu.open; } }, 3000L), "throw back to list");
        check(a.menu.status.getText().equals("App stopped: error") && a.store.fails("probe") == 1 && a.store.enabled("probe"), "first throw");
        a.openApp("probe");
        check(await(new Cond() { public boolean ok() { return !a2(panel).store.enabled("probe"); } }, 3000L), "second throw switches off");
        pump(200L);
        check("throw".equals(a.store.why("probe")) && a.menu.items[1].text.indexOf("Off after two failures") >= 0, "why " + a.store.why("probe"));
        check(read(Pcm4acAppsStore.request()).indexOf("enabled probe 0 throw") >= 0, "off request");

        // A hanging app: timeout.
        a.toggle(a.menu.items[1]);
        a.store.setSetting("probe", "mode", "sleep");
        Pcm4acAppsRunner.LOAD_MS = 1000L;
        Pcm4acAppsRunner.CALL_MS = 500L;
        a.openApp("probe");
        check(await(new Cond() { public boolean ok() { return a2(panel).menu != null && a2(panel).menu.open; } }, 5000L), "timeout back to list");
        check(a.menu.status.getText().equals("App stopped: not responding") && a.store.fails("probe") == 1, "timeout counted");

        // Memory: refused before load; floor while loaded (not counted).
        a.store.setSetting("probe", "mode", "good");
        long saved = Pcm4acAppsRunner.OPEN_HEADROOM;
        Pcm4acAppsRunner.OPEN_HEADROOM = Long.MAX_VALUE;
        a.openApp("probe");
        check(a.menu.open && a.menu.status.getText().equals("Not enough memory"), "heap gate");
        Pcm4acAppsRunner.OPEN_HEADROOM = saved;
        a.openApp("probe");
        check(await(new Cond() { public boolean ok() { return labelWith(a2(panel).view, "hello") != null; } }, 3000L), "opens with memory");
        Pcm4acAppsRunner.RUN_FLOOR = Long.MAX_VALUE;
        check(await(new Cond() { public boolean ok() { return a2(panel).menu != null && a2(panel).menu.open; } }, 3000L), "memory floor stops");
        Pcm4acAppsRunner.RUN_FLOOR = 3L << 20;
        check(a.menu.status.getText().equals("Not enough memory") && a.store.fails("probe") == 1, "memory not counted");

        // Settled marker after SETTLE_MS; leaving the screen closes all.
        Pcm4acAppsRunner.SETTLE_MS = 200L;
        a.openApp("probe");
        check(await(new Cond() { public boolean ok() { return read(Pcm4acAppsStore.request()).indexOf("settled probe") >= 0; } }, 3000L), "settled");
        Pcm4acPage.leaving(root);
        check((a.menu == null || !a.menu.open) && (a.view == null || !a.view.open) && !panel.open && a.runners.isEmpty(), "leaving closes and stops");

        // Kill switch.
        put(Pcm4acAppsStore.tmp + "/pcm4ac-apps-off", "");
        panel.show();
        check(panel.rows[Pcm4acPage.APPS].line1.getText().equals("All apps switched off"), "kill switch row");
        Pcm4acApps.open(panel);
        a = (Pcm4acApps)panel.apps;
        check(!a.menu.items[2].live && a.menu.items[0].kind == Pcm4acAppsMenu.NOTE, "kill switch list");
        a.openApp("probe");
        check(a.view == null || !a.view.open, "kill switch blocks open");

        System.out.println("Pcm4acAppsTest PASS " + checks + " checks");
        System.exit(0);
    }

    static Pcm4acApps a2(Pcm4acPage.Panel p) { return (Pcm4acApps)p.apps; }

    static byte[] trim(byte[] b, int n) {
        byte[] r = new byte[n];
        System.arraycopy(b, 0, r, 0, n);
        return r;
    }

    static String longText(int n) {
        StringBuffer b = new StringBuffer();
        for (int i = 0; i < n; i++) b.append(i % 10 == 9 ? ' ' : 'x');
        return b.toString();
    }
}
