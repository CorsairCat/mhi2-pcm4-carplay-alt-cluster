package local.pcm4;

import java.io.File;
import com.elektrobit.hmi.widgets.core.*;
import de.audi.atip.hmi.event.GestureEvent;
import de.audi.atip.hmi.event.KeyEvent;

/**
 * Host test of the wireless Stage7 page (0.6.0 B1 layout: stock CAR settings
 * items beside the car picture, cluster view popup, status in the title bar)
 * and its wireless switches, on the widget stubs of stage7/tests/make_stubs.py
 * (helper logic only; OEM rendering untested):
 * java local.pcm4.Stage7FlagsTest
 */
public final class Stage7FlagsTest {
    static void check(boolean ok, String what) {
        if (!ok) throw new AssertionError(what);
    }

    static String read(File f) throws Exception {
        return Stage6Settings.read(f.getPath(), 256);
    }

    static void cluster(int c) throws Exception {
        java.lang.reflect.Field f = Stage6Settings.class.getDeclaredField("uiCluster");
        f.setAccessible(true);
        f.setInt(null, c);
    }

    static void profile(int p) throws Exception {
        java.lang.reflect.Field f = Stage6Settings.class.getDeclaredField("uiProfile");
        f.setAccessible(true);
        f.setInt(null, p);
    }

    /** Car types of the fixture's stock car picture (its bitmap list length); 0: a plain Widget. */
    static int carTypes = 21;

    /** The stock CAR screen order: background, car picture, title bar, gradient, list. */
    static ScreenWidget stock() {
        ScreenWidget root = new ScreenWidget();
        Widget background = new Widget(0, 0, 800, 480);
        background.setWidgetName("backgroundImage");
        root.add(background);
        Widget image;
        if (carTypes > 0) {
            image = new Image(0, 140, 555, 368);
            com.elektrobit.hmi.widgets.core.renderer.ImageRenderer r = new com.elektrobit.hmi.widgets.core.renderer.ImageRenderer(image);
            r.setBitmapWidths(new int[carTypes]);
            r.setBitmapHeights(new int[carTypes]);
        } else image = new Widget(0, 140, 555, 368);
        image.setWidgetName("carImage");
        root.add(image);
        Widget bar = new Widget(0, 0, 800, 50);
        bar.setWidgetName("titleBar");
        root.add(bar);
        Label title = new Label(70, 7, 710, 35);
        title.setWidgetName("screenTitleLabel");
        title.setRenderer(new com.elektrobit.hmi.widgets.core.renderer.LabelRenderer(title));
        title.setText("Car settings");
        bar.add(title);
        Widget gradient = new Widget(0, 50, 800, 360);
        gradient.setWidgetName("gradientOverlay");
        root.add(gradient);
        ListMenu list = new ListMenu(319, 50, 481, 360);
        list.setWidgetName("listMenu");
        root.add(list);
        for (int i = 0; i < 4; i++) {
            Button row = new Button(0, 0, 478, 120);
            row.setWidgetName("stock-row-" + i);
            list.add(row);
        }
        return root;
    }

    /** Stock LastmodeHandler stand-in: setLastmode stores a valid app (StartupState.setLastmode). */
    static final class FakeLastmode implements de.audi.atip.start.ILastmodeHandler {
        int lastmode = 7, audio = 1, sets, persisted = -1;
        boolean homeValid = true, homeAudio, fail;
        public int getLastmode(int t) { if (fail) throw new IllegalStateException("no startup state"); check(t == -1, "terminal"); return lastmode; }
        public int getLastmodeAudio(int t) { check(t == -1, "audio terminal"); return audio; }
        public void setLastmode(int t, int app, boolean persist) {
            check(t == -1 && persist, "stock call shape"); sets++;
            if (isValidLastmode(app)) { lastmode = app; persisted = app; }
        }
        public boolean isValidLastmode(int app) { return app == 40 ? homeValid : app == 1 || app == 2 || app == 7; }
        public boolean isValidAudioLastmode(int app) { return app == 40 ? homeAudio : app == 1 || app == 2; }
    }
    static FakeLastmode lastmode;
    static String guard(FakeLastmode h) { lastmode = h; return Stage7Page.lastmodeGuard(); }
    static void locale(final java.util.Locale locale) {
        Widget.framework = locale == null ? null : new de.audi.atip.base.IFrameworkAccess() {
            public de.audi.atip.start.ILastmodeHandler getLastmodeHandler() { return lastmode; }
            public de.audi.atip.i18n.ILanguageManager getLanguageMgr() {
                return new de.audi.atip.i18n.ILanguageManager() {
                    public de.audi.atip.i18n.Language getCurrentLanguage(String component) {
                        return new de.audi.atip.i18n.Language(locale);
                    }
                };
            }
        };
    }

    static void files(File images, int types) throws Exception {
        int[] ids = new int[types + 2];
        System.arraycopy(Stage7Page.Cockpit.COCKPIT, 0, ids, 0, types);
        ids[types] = 1100203;
        ids[types + 1] = 600150;
        for (int i = 0; i < ids.length; i++) {
            File f = new File(images, (ids[i] / 100000) + "/" + ids[i] + ".png");
            f.getParentFile().mkdirs();
            Stage6Settings.write(f.getPath(), "x");
        }
    }

    static void delete(File f) {
        File[] files = f.listFiles();
        for (int i = 0; files != null && i < files.length; i++) delete(files[i]);
        f.delete();
    }

    static Stage7Page.Panel page(ScreenWidget root) throws Throwable {
        Stage7Page.decorate(root, "add\n");
        root.connectTree();
        return ((Stage7Page.Entry)((ListMenu)Stage7Page.find(root, "listMenu")).getChildren().get(4)).panel;
    }

    /** The visible dial preview as mask*3+mode, -1 for none (and at most one). */
    static void tap(Widget root, int x, int y) {
        GestureEvent e = new GestureEvent();
        root.touchScreenPressed(e, x, y);
        root.touchScreenReleased(new GestureEvent(), x, y);
    }
    static int preview(Stage7Page.Cockpit c) {
        int found = -1;
        for (int s = 0; s < c.dial.length; s++)
            for (int m = 0; c.dial[s] != null && m < 3; m++)
                if (c.dial[s][m].isVisible()) {
                    check(found < 0, "one preview");
                    found = s * 3 + m;
                }
        return found;
    }

    /** True if every widget of the cockpit is hidden. */
    static boolean hidden(Stage7Page.Cockpit c) {
        java.util.ArrayList all = c.layers();
        for (int i = 0; i < all.size(); i++)
            if (((Widget)all.get(i)).isVisible()) return false;
        return true;
    }

    /** 0.6.2: cockpit picture, fade and dial preview, and every fallback to the stock car picture. */
    static void cockpit(File images, File art, File dir) throws Throwable {
        files(images, 22);
        carTypes = 21;
        Image.carType = 5;                                   // 911 Carrera coupé
        profile(256);                                        // cluster display on, map + instructions
        ScreenWidget root = stock();
        Stage7Page.Panel panel = page(root);
        Widget car = Stage7Page.find(root, "carImage");
        Stage7Page.Cockpit c = panel.cockpit;
        check(c != null && c.types == 21 && c.dial != null && Stage7Page.Cockpit.note.equals("cockpit 21 types"), "cockpit " + Stage7Page.Cockpit.note);
        java.util.ArrayList layers = c.layers();
        int masks = 0;
        for (int s = 0; s < Stage7PageArt.BOX.length; s++) {
            boolean used = false;
            for (int t = 0; t < 21; t++) used |= Stage7Page.Cockpit.mask(t) == s;
            check(used == (c.dial[s] != null), "previews for the masks of types 0..20 only: " + s);
            if (used) masks++;
        }
        int L = 1 + 3 * masks + 1;
        check(layers.size() == L && c.fade.length == 1 && layers.get(L - 1) == c.fade[0],
            "layers: cockpit + 3 previews per mask + our fade last");
        for (int i = 0; i < layers.size(); i++) check(root.getChildren().get(2 + i) == layers.get(i), "order " + i);
        check(root.getChildren().get(1) == car && ((Widget)root.getChildren().get(2 + L)).getWidgetName().equals("titleBar")
            && ((Widget)root.getChildren().get(3 + L)).getWidgetName().equals("gradientOverlay"), "under the stock gradient");
        check(c.picture.getX() == -58 && c.picture.getY() == 62 && c.picture.getWidth() == 598 && c.picture.getHeight() == 348
            && c.picture.getHAlign() == 0 && c.picture.getVAlign() == 0 && c.picture.depends, "cockpit geometry: cropped at the bar");
        /* 0.6.7: nothing of the cockpit, previews or fade reaches the bottom bar (top y 410). */
        for (int i = 0; i < layers.size(); i++) {
            Widget w = (Widget)layers.get(i);
            check(w.getY() + w.getHeight() <= Stage7Page.Cockpit.BAR_TOP, "layer " + w.getWidgetName() + " ends above the bar");
        }
        Widget fadeLayer = Stage7Page.find(root, "gradientOverlay");
        check(Stage7Page.Cockpit.BAR_TOP == 410 && fadeLayer.getY() + fadeLayer.getHeight() <= 410, "stock fade ends at the bar");
        com.elektrobit.hmi.widgets.core.renderer.ImageRenderer r = (com.elektrobit.hmi.widgets.core.renderer.ImageRenderer)c.picture.getRenderer();
        check(r.ids.length == 21 && r.ids[0] == 1100157 && r.ids[20] == 1100398 && r.scaleMode == 0
            && r.getBitmapWidths()[20] == 598 && r.getBitmapHeights()[20] == 379, "cockpit bitmaps");
        /* 0.6.8: our own fade, exactly SettingsScreenFactory$60, right above the previews. */
        Image fade = c.fade[0];
        com.elektrobit.hmi.widgets.core.renderer.ImageRenderer fr = (com.elektrobit.hmi.widgets.core.renderer.ImageRenderer)fade.getRenderer();
        check(fade.getWidgetName().equals("pcm4-stage7-fade") && fade.getX() == 0 && fade.getY() == 50 && fade.getWidth() == 800
            && fade.getHeight() == 360 && fr.scaleMode == 1 && fr.scaleY == 360f && fr.ids.length == 1 && fr.ids[0] == 1100203
            && fr.getBitmapWidths()[0] == 800 && fr.getBitmapHeights()[0] == 1 && root.getChildren().size() == 8 + L
            && root.getChildren().indexOf(fade) == 1 + L, "own fade " + root.getChildren().indexOf(fade));
        Widget carFade = Stage7Page.find(root, "gradientOverlay");
        check(c.carFade == carFade && carFade.isVisible() && !fade.isVisible(), "CAR fade untouched until shown");
        check(hidden(c) && car.isVisible(), "hidden until opened");
        /* The preview PNGs: written once, read back, loaded by file URI. */
        for (int s = 0; s < c.dial.length; s++)
            for (int m = 0; c.dial[s] != null && m < 3; m++) {
                int[] box = Stage7PageArt.BOX[s];
                check(c.dial[s][m].getX() == -58 + box[0] && c.dial[s][m].getY() == 62 + box[1]
                    && c.dial[s][m].getWidth() == box[2] && c.dial[s][m].getHeight() == box[3], "preview on its dial " + s + m);
                File f = new File(c.dial[s][m].uri);
                byte[] png = Stage7PageArt.png(s, m);
                check(f.getParentFile().equals(art) && Stage7Page.Cockpit.same(f.getPath(), png) && png[1] == 'P' && png[2] == 'N'
                    && png[3] == 'G' && c.dial[s][m].getRenderer() != null
                    && ((com.elektrobit.hmi.widgets.core.renderer.ImageRenderer)c.dial[s][m].getRenderer()).ids == null, "art " + s + m);
            }

        /* Open: stock picture hidden, cockpit + fade shown, the preview in the 911 right dial. */
        panel.show();
        check(!car.isVisible() && c.picture.isVisible() && c.shown, "cockpit shown");
        check(fade.isVisible() && !carFade.isVisible(), "exactly one gradient: ours");
        int k911 = Stage7Page.Cockpit.mask(5);
        check(preview(c) == k911 * 3 + 2, "both " + preview(c));
        Image d = c.dial[k911][2];
        int[] b911 = Stage7PageArt.BOX[k911];
        check(d.getX() == -58 + b911[0] && d.getY() == 62 + b911[1] && b911[0] > 150 && b911[0] + b911[2] < 205
            && b911[1] > 80 && b911[1] + b911[3] < 134, "911 dial position " + d.getX() + "," + d.getY());
        /* The preview follows the profile live. */
        profile(256 | 1);
        panel.refresh();
        check(preview(c) == k911 * 3 && panel.rows[Stage7Page.MODE].subtitle().equals("Map only"), "map");
        profile(256 | 2);
        panel.refresh();
        check(preview(c) == k911 * 3 + 1 && panel.rows[Stage7Page.MODE].subtitle().equals("Instructions only"), "instructions");
        profile(2);                                          // cluster display off
        panel.refresh();
        check(preview(c) == -1 && c.picture.isVisible(), "override off: no preview");
        profile(-1);                                         // settings unknown
        panel.refresh();
        check(preview(c) == -1 && c.picture.isVisible(), "unknown: no preview");
        profile(256);
        panel.refresh();
        check(preview(c) == k911 * 3 + 2, "back on");
        /* The popup covers the page; choosing closes it and the page shows the result.
           0.6.8: no preview while the popup is open (it drew over the popup), and
           the popup is the last child of the screen even if something was added after it. */
        Widget late = new Widget(0, 0, 1, 1);
        root.add(late);
        panel.rows[Stage7Page.MODE].fireEvent();
        java.util.ArrayList kids = root.getChildren();
        check(panel.popup.isVisible() && c.picture.isVisible() && preview(c) == -1, "popup over the cockpit, no preview");
        check(kids.get(kids.size() - 1) == panel.popup && kids.contains(late) && panel.popup.getParent() == root, "popup topmost");
        panel.refresh();
        check(preview(c) == -1, "no preview on a refresh under the popup");
        panel.popup.closer.fireEvent();
        check(!panel.popup.open && preview(c) == k911 * 3 + 2, "preview back after the popup");
        root.remove(late);
        /* Close: everything of ours hidden, the stock picture back. */
        Stage7Page.leaving(root);
        check(car.isVisible() && hidden(c) && preview(c) == -1 && !c.shown, "restored on close");
        check(!fade.isVisible() && carFade.isVisible(), "CAR fade restored on close");
        /* A CAR fade hidden by the screen itself stays hidden. */
        carFade.setVisible(false);
        panel.show();
        check(fade.isVisible() && !carFade.isVisible(), "own fade with the CAR one hidden");
        panel.close(false);
        check(!fade.isVisible() && !carFade.isVisible(), "CAR fade visibility kept");
        carFade.setVisible(true);
        /* Back key closes the same way. */
        panel.show();
        check(!car.isVisible() && preview(c) == k911 * 3 + 2, "reopened");
        check(Stage7Page.back(root, new KeyEvent(15), true) && car.isVisible() && hidden(c), "back restores");
        /* A stock picture hidden by the screen itself stays hidden after the page. */
        car.setVisible(false);
        panel.show();
        panel.close(false);
        check(!car.isVisible(), "stock visibility kept");
        car.setVisible(true);

        /* A big dial (GT3 RS, 1100351 overlay) uses its own mask. */
        Image.carType = 13;
        panel.show();
        int big = Stage7Page.Cockpit.mask(13);
        check(big != k911 && preview(c) == big * 3 + 2 && c.dial[big][2].getX() == -58 + Stage7PageArt.BOX[big][0]
            && Stage7PageArt.BOX[big][2] > Stage7PageArt.BOX[k911][2], "large dial " + preview(c));
        panel.close(false);
        /* Unknown car type, or the mapper failing: the stock picture stays, no preview. */
        Image.carType = 21;
        panel.show();
        check(car.isVisible() && !c.picture.isVisible() && preview(c) == -1 && panel.open, "type beyond the list");
        panel.close(false);
        Image.carType = -99;
        panel.show();
        check(car.isVisible() && !c.picture.isVisible() && preview(c) == -1 && panel.open, "mapper failure");
        panel.close(false);
        check(car.isVisible(), "still stock");
        Image.carType = 5;

        /* Region list lengths: CN 16 types need no 1100354; ER 17, US 21, P1502 22; others refused. */
        int[] lengths = { 16, 17, 21, 22, 15, 23, 0 };
        for (int k = 0; k < lengths.length; k++) {
            carTypes = lengths[k];
            Stage7Page.Panel p = page(stock());
            boolean ok = lengths[k] >= 16 && lengths[k] <= 22;
            check((p.cockpit != null) == ok && (!ok || p.cockpit.types == lengths[k]), "types " + lengths[k] + ": " + Stage7Page.Cockpit.note);
        }
        new File(images, "11/1100354.png").delete();
        carTypes = 17;
        check(page(stock()).cockpit == null && Stage7Page.Cockpit.note.equals("cockpit off: bitmap 1100354 absent"), "ER bitmap missing");
        carTypes = 16;
        check(page(stock()).cockpit != null, "CN without 1100354");
        /* Only the CAR page's strip (600150): our fade uses it. */
        new File(images, "11/1100203.png").delete();
        Stage7Page.Panel p = page(stock());
        check(p.cockpit != null && ((com.elektrobit.hmi.widgets.core.renderer.ImageRenderer)p.cockpit.fade[0].getRenderer()).ids[0] == 600150,
            "fade from 600150");
        new File(images, "6/600150.png").delete();
        ScreenWidget plain = stock();
        p = page(plain);
        check(p.cockpit == null && Stage7Page.Cockpit.note.equals("cockpit off: fade bitmaps absent")
            && plain.getChildren().size() == 8, "fade bitmap missing: stock tree (both popups)");
        p.show();
        check(Stage7Page.find(plain, "carImage").isVisible() && p.open && Stage7Page.find(plain, "gradientOverlay").isVisible()
            && Stage7Page.find(plain, "pcm4-stage7-fade") == null, "fade bitmap missing: stock picture, CAR fade untouched");
        p.close(false);
        files(images, 22);
        /* 0.6.8: no CAR gradient on the screen (a cached ref widget): cockpit with our fade. */
        ScreenWidget bare = stock();
        bare.remove(Stage7Page.find(bare, "gradientOverlay"));
        p = page(bare);
        check(p.cockpit != null && p.cockpit.carFade == null, "no CAR gradient: cockpit on");
        p.show();
        check(p.cockpit.shown && p.cockpit.fade[0].isVisible(), "no CAR gradient: own fade shown");
        p.close(false);
        check(!p.cockpit.fade[0].isVisible(), "no CAR gradient: own fade hidden on close");
        /* The preview cannot be written: cockpit without it. */
        carTypes = 21;
        Stage7Page.Cockpit.artDir = new File(dir, "missing/art").getPath();
        p = page(stock());
        check(p.cockpit != null && p.cockpit.dial == null && Stage7Page.Cockpit.note.endsWith("no dial preview"), "no art dir");
        p.show();
        check(p.cockpit.shown && p.cockpit.picture.isVisible(), "cockpit without preview");
        p.close(false);
        /* A wrong file in its place is rewritten. */
        Stage7Page.Cockpit.artDir = art.getPath();
        Stage6Settings.write(new File(art, "pcm4-stage7-dial-0-0.png").getPath(), "not a png");
        check(page(stock()).cockpit.dial != null && Stage7Page.Cockpit.same(new File(art, "pcm4-stage7-dial-0-0.png").getPath(),
            Stage7PageArt.png(0, 0)), "art rewritten");
        /* 0.6.7: the unit's j9 cannot rename (File.renameTo false). A ".new"
           directory beside every preview makes both a ".new" write and a
           rename from it impossible; the previews are written in place. */
        delete(art);
        art.mkdir();
        for (int s = 0; s < Stage7PageArt.BOX.length; s++)
            for (int m = 0; m < 3; m++) {
                File blocker = new File(art, "pcm4-stage7-dial-" + s + "-" + m + ".png.new");
                check(blocker.mkdir(), "blocker");
            }
        Stage6Settings.write(new File(art, "pcm4-stage7-dial-1-2.png").getPath(), "stale");
        p = page(stock());
        check(p.cockpit != null && p.cockpit.dial != null && Stage7Page.Cockpit.note.equals("cockpit 21 types"),
            "previews without rename: " + Stage7Page.Cockpit.note);
        for (int s = 0; s < Stage7PageArt.BOX.length; s++)
            for (int m = 0; p.cockpit.dial[s] != null && m < 3; m++) {
                check(Stage7Page.Cockpit.same(new File(art, "pcm4-stage7-dial-" + s + "-" + m + ".png").getPath(),
                    Stage7PageArt.png(s, m)), "preview in place " + s + m);
                File blocker = new File(art, "pcm4-stage7-dial-" + s + "-" + m + ".png.new");
                check(blocker.isDirectory() && blocker.list().length == 0, "no .new file " + s + m);
            }
        /* The test mode never touches the stock tree. */
        ScreenWidget untouched = stock();
        Stage7Page.decorate(untouched, "test\n");
        check(untouched.getChildren().size() == 5, "test mode");
        delete(images);
        delete(art);
        art.mkdir();
        profile(-1);
    }

    /** Stand-in HMI dispatcher: queues events; drops the next {@code drop} posts. */
    static final class Dispatcher implements de.audi.atip.hmi.event.EventDispatcher {
        final java.util.ArrayList queue = new java.util.ArrayList();
        int drop, posts;
        public synchronized de.esolutions.fw.util.commons.job.Job postEvent(de.audi.atip.hmi.event.ATIPEvent e) {
            posts++;
            if (drop > 0) drop--; else queue.add(e);
            return null;
        }
        void drain() {
            for (;;) {
                de.audi.atip.hmi.event.RunnableEvent e;
                synchronized (this) { if (queue.isEmpty()) return; e = (de.audi.atip.hmi.event.RunnableEvent)queue.remove(0); }
                e.dispatch();
            }
        }
    }

    static Stage7Page.Panel panel(Stage7Page.Entry e) { return e.panel; }
    static boolean noMultiLine(Widget w) {
        java.util.ArrayList scan = new java.util.ArrayList(); scan.add(w);
        while (!scan.isEmpty()) {
            Widget x = (Widget)scan.remove(scan.size() - 1);
            if (x instanceof MultiLine) return false;
            if (x.getChildren() != null) scan.addAll(x.getChildren());
        }
        return true;
    }
    /** The 0.6.9 row widget tree with the stock MultiLine, in its own list; {Button, MultiLine}. */
    static Widget[] stockItem(String text) {
        ListMenu list = new ListMenu(319, 50, 481, 360);
        Button b = new Button(0, 0, 478, 120);
        b.setRenderer(new com.elektrobit.hmi.widgets.core.renderer.GroupButtonRenderer(b));
        VGroup column = new VGroup(0, 0, 478, 120);
        column.setRenderer(new com.elektrobit.hmi.widgets.core.renderer.VGroupRenderer(column));
        column.setItemSpacing(new int[]{0, 0, 0});
        HGroup line = new HGroup(0, 0, 478, 52);
        line.setRenderer(new com.elektrobit.hmi.widgets.core.renderer.HGroupRenderer(line));
        line.setItemSpacing(new int[]{20, 0});
        line.add(Stage7Page.label(0, 0, 438, 48, 1, 39, null));
        MultiLine m = new MultiLine(20, 0, 438, 72);
        com.elektrobit.hmi.widgets.core.renderer.MultiLineRenderer mr = new com.elektrobit.hmi.widgets.core.renderer.MultiLineRenderer(m);
        mr.setFonts(de.audi.tghu.system.hmi.porschehigh.FontFactory.getFonts(7)); m.setRenderer(mr);
        m.setLineSpacing(30); m.setMaxNumLines(2); m.setWrapMode(1);
        m.add(Stage7Page.label(0, 0, 438, 35, 7, 25, Stage7Page.INFO_COLORS));
        column.add(line); column.add(m); b.add(column); list.add(b);
        list.connectTree();
        m.setText(text);
        list.managePaint(); m.managePaint();
        return new Widget[]{b, m};
    }
    /** Busy (a UI request pending in the worker) or idle, through the real Stage6Settings state. */
    static void busy(boolean on, String result) throws Exception {
        java.lang.reflect.Field running = Stage6Settings.class.getDeclaredField("running");
        running.setAccessible(true);
        if (on) {
            java.lang.reflect.Constructor ec = Stage6Settings.Engine.class.getDeclaredConstructors()[0];
            ec.setAccessible(true);
            Object engine = ec.newInstance(new Object[]{null, null, "/nonexistent/", "/nonexistent/pcm4-db-", Boolean.TRUE});
            java.lang.reflect.Constructor c = Stage6Settings.class.getDeclaredConstructor(new Class[]{Stage6Settings.Engine.class});
            c.setAccessible(true);
            Object worker = c.newInstance(new Object[]{engine});
            java.lang.reflect.Field pending = Stage6Settings.class.getDeclaredField("uiPending");
            pending.setAccessible(true);
            pending.set(worker, "cluster-on");
            running.set(null, worker);
        } else running.set(null, null);
        java.lang.reflect.Field r = Stage6Settings.class.getDeclaredField("uiResult");
        r.setAccessible(true);
        r.set(null, result);
    }

    /** 0.6.7: the page stuck on "Saving" with greyed rows after the save had
     *  finished (emulator, 0.6.6): the worker's notify (one posted refresh)
     *  is lost. The bounded re-check un-greys it; no events when idle. */
    static void savingRecheck(Stage7Page.Panel panel) throws Throwable {
        Dispatcher d = new Dispatcher();
        de.audi.atip.hmi.HMIService saved = Widget.hmiService;
        final Dispatcher fd = d;
        Widget.hmiService = new de.audi.atip.hmi.HMIService() { public de.audi.atip.hmi.event.EventDispatcher getEventDispatcher() { return fd; } };
        try {
            profile(292);
            busy(true, "Saving settings...");
            panel.refresh();
            check(!panel.rows[Stage7Page.MODE].isEnabled() && panel.status.getText().equals("Saving settings..."), "greyed while saving");
            /* The worker finishes; its notify is posted and lost. */
            busy(false, "Settings saved");
            d.drop = 1;
            panel.changed();
            check(d.posts == 1 && d.queue.isEmpty(), "first refresh lost");
            long start = System.currentTimeMillis(), until = start + 3000;
            while (System.currentTimeMillis() < until && !panel.rows[Stage7Page.MODE].isEnabled()) { d.drain(); Thread.sleep(20); }
            long took = System.currentTimeMillis() - start;
            check(panel.rows[Stage7Page.MODE].isEnabled() && panel.status.getText().equals("Settings saved") && took <= 2000,
                "un-greyed after a lost refresh in " + took + " ms");
            /* Idle: no further events. */
            Thread.sleep(1600);
            d.drain();
            int idle = d.posts;
            Thread.sleep(1600);
            d.drain();
            check(d.posts == idle, "no events when idle: " + (d.posts - idle));
            /* Saving shown for 2.2 s: at most one re-check per RECHECK_MS. */
            busy(true, "Saving settings...");
            int before = d.posts;
            panel.refresh();
            until = System.currentTimeMillis() + 2200;
            while (System.currentTimeMillis() < until) { d.drain(); Thread.sleep(20); }
            int during = d.posts - before;
            check(during >= 2 && during <= 4, "bounded re-checks while saving: " + during);
            /* Closed while saving: the re-checks stop. */
            panel.open = false;
            Thread.sleep(Stage7Page.Panel.RECHECK_MS + 200);
            d.drain();
            int closed = d.posts;
            Thread.sleep(Stage7Page.Panel.RECHECK_MS * 2);
            d.drain();
            check(d.posts == closed, "no re-check after close");
            panel.open = true;
            busy(false, "Settings saved");
            panel.refresh();
            Thread.sleep(Stage7Page.Panel.RECHECK_MS + 200);
            d.drain();
        } finally {
            busy(false, "Database not loaded");
            Widget.hmiService = saved;
            profile(-1);
            panel.refresh();
        }
    }

    /** 0.6.7 root cause: setInvalid alone never produces a frame. Each refresh
     *  while open asks for exactly one redraw (the stock FocusManagerPorsche
     *  redraw via Widget.requestRedraw); a finished save adds the stock
     *  delayedRedraw; none from the constructor or when closed. */
    static void redrawCheck(Stage7Page.Panel panel) throws Throwable {
        com.elektrobit.hmi.widgets.manager.TerminalPorsche t = panel.getTerminalImpl();
        if (t == null) { t = new com.elektrobit.hmi.widgets.manager.TerminalPorsche(); panel.setTerminalImpl(t); }
        com.elektrobit.hmi.widgets.manager.StubFocus f = t.focus;
        int r0 = f.redraws, d0 = f.delayed;
        panel.refresh();
        check(f.redraws == r0 + 1 && f.delayed == d0, "one redraw per refresh while open");
        panel.refresh();
        check(f.redraws == r0 + 2 && f.delayed == d0, "again one redraw");
        /* A save finishes: the refresh showing it also asks for the delayed redraw. */
        busy(true, "Saving settings...");
        panel.refresh();
        busy(false, "Settings saved");
        int r1 = f.redraws;
        panel.refresh();
        check(f.redraws == r1 + 1 && f.delayed == d0 + 1, "save done: redraw + delayed redraw");
        busy(false, "Database not loaded");
        /* Closed: refresh draws nothing. */
        panel.open = false;
        int r2 = f.redraws;
        panel.refresh();
        check(f.redraws == r2 && f.delayed == d0 + 1, "no redraw when closed");
        panel.open = true;
        /* Constructor: no redraw, also not through the stock list's window. */
        ListMenu stockList = new ListMenu(319, 50, 481, 360);
        com.elektrobit.hmi.widgets.manager.TerminalPorsche st = new com.elektrobit.hmi.widgets.manager.TerminalPorsche();
        de.audi.atip.hmi.AbstractWindow window = new de.audi.atip.hmi.AbstractWindow() {};
        st.window = window;
        stockList.setTerminalImpl(st);
        Stage7Page.Panel fresh = new Stage7Page.Panel(stockList, null);
        check(window.reposts == 0 && st.focus.redraws == 0, "no redraw from the constructor");
        /* Open without its own terminal: the stock window's repaint event. */
        fresh.open = true;
        fresh.refresh();
        check(window.reposts == 1, "fallback repaint event");
        fresh.open = false;
        panel.refresh();
    }

    /** 0.6.8: every preview PNG has its mask's size and no visible pixel
     *  outside the mask (the stock overlay's shape of the visible dial). */
    static void masks() throws Throwable {
        check(Stage7PageArt.TYPE_MASK.length == 22 && Stage7PageArt.SPANS.length == Stage7PageArt.BOX.length, "mask tables");
        for (int t = 0; t < 22; t++) {
            int k = Stage7Page.Cockpit.mask(t);
            check(k >= 0 && k < Stage7PageArt.BOX.length, "type mask " + t);
            int[] box = Stage7PageArt.BOX[k];
            check(box[1] + box[3] <= Stage7Page.Cockpit.SHOWN_H && box[0] + box[2] <= Stage7Page.Cockpit.W, "mask inside the shown cockpit " + t);
        }
        for (int k = 0; k < Stage7PageArt.BOX.length; k++) {
            int w = Stage7PageArt.BOX[k][2], h = Stage7PageArt.BOX[k][3];
            int[] sp = Stage7PageArt.SPANS[k];
            check(sp.length == 2 * h, "spans " + k);
            int inside = 0;
            for (int m = 0; m < 3; m++) {
                java.awt.image.BufferedImage im = javax.imageio.ImageIO.read(new java.io.ByteArrayInputStream(Stage7PageArt.png(k, m)));
                check(im != null && im.getWidth() == w && im.getHeight() == h, "png size " + k + m);
                for (int y = 0; y < h; y++)
                    for (int x = 0; x < w; x++) {
                        int a = im.getRGB(x, y) >>> 24;
                        boolean in = x >= sp[2 * y] && x <= sp[2 * y + 1];
                        check(in || a == 0, "preview pixel outside mask " + k + "-" + m + " at " + x + "," + y);
                        if (in && a > 200) inside++;
                    }
            }
            check(inside > 3 * w * h / 2, "mask mostly opaque " + k);
            /* The left of the dial is cut (tach housing): some middle row starts right of the box edge. */
            check(sp[h] > 2 || sp[h + 1] > 2, "mask " + k);
        }
    }

    public static void main(String[] args) throws Throwable {
        File dir = File.createTempFile("pcm4-flags-", "");
        check(dir.delete() && dir.mkdir(), "temp dir");
        File state = new File(dir, "pcm4-flags-state"), request = new File(dir, "pcm4-flags-request");
        Stage7Page.Flags.statePath = state.getPath();
        Stage7Page.Flags.requestPath = request.getPath();
        File images = new File(dir, "images"), art = new File(dir, "art");
        check(art.mkdir(), "art dir");
        Stage7Page.Cockpit.imageRoot = images.getPath();   // absent until the cockpit tests
        Stage7Page.Cockpit.artDir = art.getPath();
        try {
            /* Parsing and defaults: vehicle on, eap off, motion on, cluster zoom on, cluster turn-by-turn on. */
            boolean[] d = Stage7Page.Flags.parse(null);
            check(d[0] && !d[1] && d[2] && d[3] && d[4] && d.length == 5, "defaults");
            check(Stage7Page.Flags.KEYS[3].equals("zoom") && Stage7Page.Flags.KEYS[4].equals("tbt"), "zoom, tbt keys");
            d = Stage7Page.Flags.parse("zoom=0\n");
            check(d[0] && !d[1] && d[2] && !d[3] && d[4], "zoom off");
            d = Stage7Page.Flags.parse("tbt=0\n");
            check(d[0] && !d[1] && d[2] && d[3] && !d[4], "tbt off");
            d = Stage7Page.Flags.parse("garbage\n=1\nvehicle=2\neap\n");
            check(d[0] && !d[1] && d[2], "garbage keeps defaults");
            d = Stage7Page.Flags.parse("vehicle=0\r\neap=1\nmotion=0\n");
            check(!d[0] && d[1] && !d[2], "parsed");
            d = Stage7Page.Flags.parse(" motion = 0 ");
            check(d[0] && !d[1] && !d[2], "partial");

            /* Requests: only the changed keys, atomically replaced, merged while pending. */
            Stage7Page.Flags f = new Stage7Page.Flags();
            boolean[] on = f.current(1000L);
            check(on[0] && !on[1] && on[2], "absent state = defaults");
            check(f.request(1, true, 1000L), "request");
            check(read(request).equals("eap=1\n") && !new File(request.getPath() + ".new").exists(), read(request));
            check(f.current(1001L)[1], "pending shown");
            check(f.request(2, false, 2000L) && read(request).equals("eap=1\nmotion=0\n"), "merged " + read(request));
            check(request.delete(), "keeper deletes request");
            Stage6Settings.write(state.getPath(), "vehicle=1\neap=1\nmotion=0\n");
            on = f.current(3000L);
            check(on[0] && on[1] && !on[2], "applied");
            check(f.request(0, false, 4000L) && read(request).equals("vehicle=0\n"), read(request));
            check(!f.current(10000L)[0], "waiting for keeper");
            check(request.delete(), "lost request");
            check(!f.current(10000L)[0], "within PENDING_MS");
            check(f.current(4000L + Stage7Page.Flags.PENDING_MS)[0], "expired: truth shown");
            Stage7Page.Flags.requestPath = new File(dir, "missing/req").getPath();
            check(!f.request(1, false, 20000L) && f.current(20001L)[1], "failed request");
            Stage7Page.Flags.requestPath = request.getPath();

            /* The page: the stock list place, 3 items a page, stock item tree, Back last. */
            state.delete();
            profile(-1);
            cluster(-1);
            ScreenWidget root = stock();
            /* 0.6.5: decorate runs before the stock screen connects its widgets
             * (CarScreenFactory.createScreen): no MultiLine text may be set then. */
            Stage7Page.decorate(root, "add\n");
            check(read(new File("/tmp/pcm4-stage7-health")).indexOf("PASS CarPlay entry attached; entry-subtitle=1") >= 0, "attach health line");
            ListMenu list = (ListMenu)Stage7Page.find(root, "listMenu");
            {
                Stage7Page.Panel early = ((Stage7Page.Entry)list.getChildren().get(4)).panel;
                for (int i = 0; i < Stage7Page.ORDER.length; i++) {
                    Stage7Page.Row r = early.rows[Stage7Page.ORDER[i]];
                    /* 0.6.10: plain Labels, set before connect like the headings; no MultiLine. */
                    check(r.description.getTerminalImpl() == null && r.description.getClass() == WidgetContainer.class
                        && r.description.getChildren().size() == 2 && r.description.getChildren().get(0) == r.line1
                        && r.description.getChildren().get(1) == r.line2 && !r.descriptionFailed
                        && (Stage7Page.ORDER[i] == Stage7Page.BACK_ROW || r.line1.getText().length() > 0),
                        "row subtitle labels carry text before connect " + i);
                }
                early.refresh();   // a refresh before connect stays harmless
                /* 0.6.11: the entry's subtitle is two plain Labels (no MultiLine),
                 * set before connect, one line: 42 tall in a 90 item. */
                Stage7Page.Entry first = (Stage7Page.Entry)list.getChildren().get(4);
                Widget column = (Widget)first.getChildren().get(0);
                check(column.getChildren().size() == 2 && column.getChildren().get(1) == first.description
                    && first.description.getClass() == WidgetContainer.class
                    && first.description.getX() == 20 && first.description.getWidth() == 438
                    && first.description.getChildren().size() == 2 && first.description.getChildren().get(0) == first.line1
                    && first.description.getChildren().get(1) == first.line2 && noMultiLine(first),
                    "entry: heading line + two plain subtitle labels");
                first.managePaint();
                check(first.description.getTerminalImpl() == null && first.line1.getText().equals("Cluster map and options")
                    && first.line2.getText().equals("") && !first.line2.isVisible() && !first.descriptionFailed
                    && first.subtitleFlag().equals("1"), "entry subtitle before connect");
                check(first.description.getHeight() == 42 && column.getHeight() == 90 && first.getHeight() == 90,
                    "entry one-line height " + first.description.getHeight() + "/" + column.getHeight() + "/" + first.getHeight());
                check(new Stage7Page.Text(java.util.Locale.SIMPLIFIED_CHINESE).t("Cluster map and options").equals("仪表盘地图和选项")
                    && new Stage7Page.Text(java.util.Locale.TRADITIONAL_CHINESE).t("Cluster map and options").equals("儀錶板地圖和選項")
                    && !new Stage7Page.Text(java.util.Locale.GERMAN).t("Cluster map and options").startsWith("Cluster"),
                    "entry description strings");
                Stage7Page.Panel bare = new Stage7Page.Panel(new ListMenu(319, 50, 481, 360), null);
                check(bare.rows[Stage7Page.CLUSTER].subtitle().length() > 0, "unconnected Panel constructs, subtitles set");
                /* 0.6.10 empty subtitles on first entry: the subtitle is two plain
                 * Labels at the MultiLine's place and line positions; both carry
                 * the text before and after connect, and across paints. */
                Stage7Page.Row waiting = bare.rows[Stage7Page.SPEED];
                check(waiting.description.getX() == 20 && waiting.description.getY() == 0
                    && waiting.description.getWidth() == 438 && waiting.description.getHeight() == 72
                    && waiting.line1.getX() == 0 && waiting.line1.getY() == 0 && waiting.line1.getWidth() == 438 && waiting.line1.getHeight() == 35
                    && waiting.line2.getX() == 0 && waiting.line2.getY() == 30 && waiting.line2.getWidth() == 438 && waiting.line2.getHeight() == 35
                    && waiting.line1.getRenderer() instanceof com.elektrobit.hmi.widgets.core.renderer.LabelRenderer && waiting.line2.getRenderer() instanceof com.elektrobit.hmi.widgets.core.renderer.LabelRenderer,
                    "subtitle geometry");
                boolean noMultiLine = true;
                java.util.ArrayList scan = new java.util.ArrayList(); scan.add(waiting);
                while (!scan.isEmpty()) {
                    Widget x = (Widget)scan.remove(scan.size() - 1);
                    if (x instanceof MultiLine) noMultiLine = false;
                    if (x.getChildren() != null) scan.addAll(x.getChildren());
                }
                check(noMultiLine, "no MultiLine in Row");
                waiting.describe("Show CarPlay speed limit\nFollows the phone");
                check(waiting.line1.getText().equals("Show CarPlay speed limit") && waiting.line2.getText().equals("Follows the phone")
                    && waiting.subtitle().equals("Show CarPlay speed limit\nFollows the phone"), "two lines before connect");
                waiting.describe("Map only");
                check(waiting.line1.getText().equals("Map only") && waiting.line2.getText().equals("")
                    && waiting.subtitle().equals("Map only"), "one line before connect");
                bare.connectTree();
                waiting.managePaint();
                check(waiting.line1.getText().equals("Map only") && waiting.line2.getText().equals(""), "text kept after connect");
                waiting.describe("Arrival time\nUnavailable");
                waiting.managePaint(); waiting.managePaint();
                check(waiting.line1.getText().equals("Arrival time") && waiting.line2.getText().equals("Unavailable")
                    && !waiting.descriptionFailed, "both labels after connect and paints");
                check(bare.subtitles().equals("10/10"), "subtitles count " + bare.subtitles());
                String w = Stage7Page.where(new NullPointerException());
                check(w.startsWith("java.lang.NullPointerException at local.pcm4.Stage7FlagsTest.main:"), "health frame " + w);
                /* 0.6.6 last-mode guard: CAR (7) is never left as the last mode by our page. */
                de.audi.atip.base.IFrameworkAccess saved = Widget.framework;
                locale(java.util.Locale.ENGLISH);
                FakeLastmode h = new FakeLastmode();
                check(guard(h).equals("LASTMODE 7->40") && h.persisted == 40 && h.sets == 1, "CAR -> Home");
                check(guard(h).equals("LASTMODE keep 40") && h.sets == 1, "keep non-CAR");
                h = new FakeLastmode(); h.homeAudio = true; h.audio = 2;
                check(guard(h).equals("LASTMODE 7->2") && h.persisted == 2, "Home is audio: current source");
                h = new FakeLastmode(); h.homeValid = false;
                check(guard(h).equals("LASTMODE 7->1"), "no Home: current source");
                h = new FakeLastmode(); h.homeValid = false; h.audio = 7;
                check(guard(h).equals("LASTMODE keep 7: no home or audio last mode") && h.sets == 0, "nothing to hand to");
                h = new FakeLastmode(); h.fail = true;
                String failed = guard(h);
                check(failed.startsWith("LASTMODE ERROR java.lang.IllegalStateException at local.pcm4.Stage7FlagsTest$FakeLastmode.getLastmode:"), "error frame " + failed);
                check(guard(null).equals("LASTMODE keep: no handler"), "no handler");
                Widget.framework = null;
                check(Stage7Page.lastmodeGuard().equals("LASTMODE keep: no handler"), "no framework");
                lastmode = null;
                Widget.framework = saved;
            }
            root.connectTree();
            Widget car = Stage7Page.find(root, "carImage");
            Stage7Page.Entry entry = (Stage7Page.Entry)list.getChildren().get(4);
            root.managePaint();
            check(entry.subtitle().equals("Cluster map and options") && !entry.descriptionFailed
                && entry.getHeight() == 90, "entry subtitle after connect and paint");
            root.managePaint();
            check(entry.subtitle().equals("Cluster map and options") && entry.line1.isVisible(), "entry subtitle stays");
            {
                /* A subtitle that cannot be set: one health line, no exception, still opens. */
                Stage7Page.Entry broken = new Stage7Page.Entry(new Stage7Page.Panel(new ListMenu(319, 50, 481, 360), null));
                broken.connectTree();
                broken.describe(null);
                check(!broken.descriptionFailed && broken.subtitle().equals("") && broken.heading.getText().equals("CarPlay settings"),
                    "entry subtitle null: empty, heading kept");
            }
            {
                /* 0.6.11 heights against the stock MultiLine (same widget tree as
                 * 0.6.9: Button 478x120 > VGroup > [HGroup 52, MultiLine 20,0,438x72
                 * spacing 30, 2 lines, wrap 1, template Label 438x35 font 7]). */
                Widget[] one = stockItem("Map only"), two = stockItem("Show CarPlay speed limit\nFollows the phone"), none = stockItem("");
                System.out.println("stock MultiLine heights: one " + one[1].getHeight() + "/" + one[0].getHeight()
                    + ", two " + two[1].getHeight() + "/" + two[0].getHeight() + ", empty " + none[1].getHeight() + "/" + none[0].getHeight());
                Stage7Page.Row r = panel(entry).rows[Stage7Page.ETA], next = panel(entry).rows[Stage7Page.FLAG_ROW + 3];
                r.describe("Arrival time");
                int y1 = next.getY(), h1 = panel(entry).getChildren().size();
                check(r.description.getHeight() == one[1].getHeight() && r.getHeight() == one[0].getHeight()
                    && ((Widget)r.getChildren().get(0)).getHeight() == one[0].getHeight() && !r.line2.isVisible(),
                    "one-line row = stock one-line MultiLine item " + r.description.getHeight() + "/" + r.getHeight());
                r.describe("Arrival time\nFollows the phone");
                check(r.description.getHeight() == two[1].getHeight() && r.getHeight() == two[0].getHeight() && r.line2.isVisible(),
                    "two-line row = stock two-line MultiLine item " + r.description.getHeight() + "/" + r.getHeight());
                int y2 = next.getY();
                r.describe("Arrival time");
                int y3 = next.getY();
                check(y2 - y1 == 30 && y3 == y1 && h1 == panel(entry).getChildren().size(),
                    "list relayout on 1<->2 line flip: next row y " + y1 + " -> " + y2 + " -> " + y3);
                Stage7Page.Row back = panel(entry).rows[Stage7Page.BACK_ROW];
                check(back.description.getHeight() == none[1].getHeight() && back.getHeight() == none[0].getHeight(),
                    "empty subtitle = stock empty MultiLine item " + back.getHeight());
                check(one[1].getHeight() == 42 && one[0].getHeight() == 90 && two[1].getHeight() == 72 && two[0].getHeight() == 120
                    && Stage7Page.subtitleHeight(1) == 42 && Stage7Page.subtitleHeight(2) == 72, "stock heights 42/90, 72/120");
            }
            Stage7Page.Panel panel = entry.panel;
            check(panel.getX() == 319 && panel.getWidth() == 481 && panel.getChildren().size() == Stage7Page.ORDER.length, "list place");
            for (int i = 0; i < Stage7Page.ORDER.length; i++)
                check(panel.getChildren().get(i) == panel.rows[Stage7Page.ORDER[i]], "order " + i);
            check(panel.getChildren().get(Stage7Page.ORDER.length - 1) == panel.rows[Stage7Page.BACK_ROW], "Back last");
            check(panel.status.getParent() == Stage7Page.find(root, "titleBar") && panel.popup.getParent() == root, "status, popup attached");
            check(!panel.status.isVisible() && !panel.popup.isVisible(), "hidden until opened");
            de.audi.atip.base.IFrameworkAccess savedFramework = Widget.framework;
            locale(java.util.Locale.ENGLISH);
            FakeLastmode opened = new FakeLastmode();
            lastmode = opened;
            entry.fireEvent();
            entry.fireEvent();   // already open: no second guard call
            check(opened.lastmode == 40 && opened.sets == 1, "page open hands CAR to Home once");
            check(read(new File("/tmp/pcm4-stage7-health")).indexOf("OPEN CarPlay page; subtitles=10/10; entry-subtitle=1; LASTMODE 7->40") >= 0, "health line");
            lastmode = null; Widget.framework = savedFramework;
            check(panel.open && Widget.focus == panel && !list.isVisible() && car.isVisible() && panel.status.isVisible(), "open, car stays");
            savingRecheck(panel);
            redrawCheck(panel);
            /* No stock bitmap files: no cockpit, the 0.6.1 look, the stock tree as it was. */
            check(panel.cockpit == null && Stage7Page.Cockpit.note.startsWith("cockpit off: bitmap")
                && root.getChildren().size() == 8 && root.getChildren().get(1) == car, "no cockpit without bitmaps (two popups)");
            check(((Label)Stage7Page.find(root, "screenTitleLabel")).getText().equals("CarPlay settings"), "title");
            String[] names = { "Vehicle data", "Car app", "Motion data", "Map zoom", "Turn guidance" };
            for (int i = 0; i < 5; i++) {
                Stage7Page.Row row = panel.rows[Stage7Page.FLAG_ROW + i];
                check(row.text.getText().equals(names[i]) && row.tick != null
                    && ((com.elektrobit.hmi.widgets.core.renderer.CheckBoxRenderer)row.tick.getRenderer()).ids[0] == 1083, names[i]);
            }
            check(panel.rows[5].subtitle().equals("Range and fuel · after reconnect")
                && panel.rows[6].subtitle().equals("Wireless only · after reconnect")
                && panel.rows[7].subtitle().equals("Steadier map · after reconnect")
                && panel.rows[9].subtitle().equals("Next turn and distance")
                && panel.rows[Stage7Page.CLUSTER].text.getText().equals("Cluster map")
                && panel.rows[Stage7Page.ETA].text.getText().equals("Arrival time")
                && panel.rows[8].subtitle().indexOf('\n') < 0, "descriptions");
            check(panel.rows[5].tick.isChecked() && !panel.rows[6].tick.isChecked() && panel.rows[7].tick.isChecked()
                && panel.rows[8].tick.isChecked() && panel.rows[9].tick.isChecked(), "defaults shown");
            check(panel.rows[10] == null, "no status or hint items");
            check(panel.rows[Stage7Page.MODE].tick == null && panel.rows[Stage7Page.BACK_ROW].tick == null
                && panel.rows[Stage7Page.CLUSTER].tick != null && panel.rows[Stage7Page.SPEED].tick != null, "ticks");
            check(panel.rows[11].text.getText().equals("Back to vehicle settings"), "back item");
            /* 0.6.9 Cluster display row: third item, no tick, own popup. */
            check(panel.rows[Stage7Page.PROFILE].text.getText().equals("Cluster display") && Stage7Page.ORDER[2] == Stage7Page.PROFILE
                && panel.rows[Stage7Page.PROFILE].tick == null, "display row");
            check(panel.profiles.getParent() == root && !panel.profiles.isVisible(), "display popup attached, hidden");
            check(panel.rows[Stage7Page.PROFILE].subtitle().equals("Unavailable")
                && !panel.rows[Stage7Page.PROFILE].isEnabled(), "unknown cluster profile");
            panel.rows[Stage7Page.PROFILE].fireEvent();
            check(!panel.profiles.isVisible(), "no display popup without settings");
            /* Unknown profile: cluster view shows unavailable, the popup stays shut. */
            check(panel.rows[Stage7Page.MODE].subtitle().equals("Unavailable")
                && panel.rows[Stage7Page.CLUSTER].subtitle().equals("Settings not loaded - tap to load"), "unknown profile");
            panel.rows[Stage7Page.MODE].fireEvent();
            check(!panel.popup.isVisible(), "no popup without settings");
            check(panel.status.getText().equals("Database not loaded"), "status " + panel.status.getText());
            /* Switch taps: request written, switch shows it. */
            panel.rows[6].fireEvent();
            check(read(request).equals("eap=1\n") && panel.rows[6].tick.isChecked(), "eap tap");
            panel.rows[7].tick.fireEvent();
            check(read(request).equals("eap=1\nmotion=0\n") && !panel.rows[7].tick.isChecked(), "motion tap");
            panel.rows[8].fireEvent();
            check(read(request).equals("eap=1\nmotion=0\nzoom=0\n") && !panel.rows[8].tick.isChecked(), "zoom tap");
            panel.rows[9].fireEvent();
            check(read(request).equals("eap=1\nmotion=0\nzoom=0\ntbt=0\n") && !panel.rows[9].tick.isChecked(), "tbt tap");
            request.delete();
            Stage6Settings.write(state.getPath(), "vehicle=1\neap=1\nmotion=0\nzoom=0\ntbt=0\n");
            panel.refresh();
            check(panel.rows[6].tick.isChecked() && !panel.rows[7].tick.isChecked() && !panel.rows[8].tick.isChecked()
                && !panel.rows[9].tick.isChecked(), "applied state shown");

            /* 0.6.9 Cluster display popup: Standard / Cayenne 958, the saved choice ticked;
               choosing another queues the setting (no DB worker on the host: refused). */
            cluster(0);
            panel.refresh();
            check(panel.rows[Stage7Page.PROFILE].subtitle().equals("Standard · after reconnect")
                && panel.rows[Stage7Page.PROFILE].isEnabled(), "standard shown");
            panel.rows[Stage7Page.PROFILE].fireEvent();
            Stage7Page.Popup display = panel.profiles;
            check(display.open && display.isVisible() && Widget.focus == display.list && display.names.length == 2
                && display.heading.getText().equals("Cluster display") && display.names[0].getText().equals("Standard")
                && display.names[1].getText().equals("Cayenne 958") && display.ticks[0].isChecked() && !display.ticks[1].isChecked(), "display popup");
            check(display.getX() == 5 && display.getY() == 20 && display.getWidth() == 790 && display.getHeight() == 417, "display popup geometry");
            check(panel.shownPopup() == display && !panel.popup.open, "one popup");
            check(Stage7Page.back(root, new KeyEvent(15), true) && !display.isVisible() && panel.open && Widget.focus == panel, "back closes display popup");
            panel.rows[Stage7Page.PROFILE].fireEvent();
            display.choices[0].fireEvent();
            check(!display.isVisible(), "same display choice: nothing queued");
            panel.rows[Stage7Page.PROFILE].fireEvent();
            display.ticks[1].fireEvent();
            check(!display.isVisible() && panel.status.getText().equals("Settings unavailable - try again"), "cayenne requested " + panel.status.getText());
            check(!Stage6Settings.selectFromUi("cluster-profile-bogus"), "unknown action refused");
            cluster(1);
            panel.refresh();
            check(panel.rows[Stage7Page.PROFILE].subtitle().equals("Cayenne 958 · after reconnect"), "cayenne shown");
            panel.rows[Stage7Page.PROFILE].fireEvent();
            check(!display.ticks[0].isChecked() && display.ticks[1].isChecked(), "cayenne ticked");
            {
                java.util.ArrayList kids = root.getChildren();
                check(kids.get(kids.size() - 1) == display, "display popup topmost");
            }
            display.closer.fireEvent();
            check(!display.open && Widget.focus == panel, "display close button");
            check(new Stage7Page.Text(java.util.Locale.GERMAN).t("Saved - reconnect CarPlay to apply").equals("Gespeichert. CarPlay neu verbinden.")
                && new Stage7Page.Text(java.util.Locale.SIMPLIFIED_CHINESE).profileName(0).equals("标准")
                && new Stage7Page.Text(java.util.Locale.SIMPLIFIED_CHINESE).t("Cluster display").equals("仪表盘显示屏"), "display strings");
            cluster(-1);
            panel.uiRefused = false;
            panel.refresh();

            /* Cluster view popup (profile known: map + instructions = 0). */
            profile(256);
            panel.refresh();
            check(panel.rows[Stage7Page.MODE].subtitle().equals("Map + instructions"), "mode value, no Tap to change");
            check(panel.rows[Stage7Page.CLUSTER].tick.isChecked(), "cluster on");
            panel.rows[Stage7Page.MODE].fireEvent();
            Stage7Page.Popup popup = panel.popup;
            check(popup.isVisible() && popup.open && Widget.focus == popup.list, "popup open");
            check(popup.getX() == 5 && popup.getY() == 20 && popup.getWidth() == 790 && popup.getHeight() == 417, "popup geometry");
            check(popup.heading.getText().equals("Cluster view") && popup.names[0].getText().equals("Map only")
                && popup.names[1].getText().equals("Instructions only") && popup.names[2].getText().equals("Map + instructions"), "choices");
            check(!popup.ticks[0].isChecked() && !popup.ticks[1].isChecked() && popup.ticks[2].isChecked(), "current choice");
            check(((com.elektrobit.hmi.widgets.core.renderer.CheckBoxRenderer)popup.ticks[0].getRenderer()).ids[0] == 1085, "choice ticks");
            int frames = 0;
            for (int i = 0; i < popup.getChildren().size(); i++)
                if (popup.getChildren().get(i) instanceof Image) frames++;
            check(frames == 9, "frame images " + frames);
            /* Back closes the popup first, the page stays open. */
            check(Stage7Page.back(root, new KeyEvent(15), true) && !popup.isVisible() && panel.open && Widget.focus == panel, "back closes popup");
            /* The same choice: nothing queued. */
            panel.rows[Stage7Page.MODE].fireEvent();
            popup.choices[2].fireEvent();
            check(!popup.isVisible() && panel.status.getText().equals("Database not loaded"), "same choice");
            /* Another choice: the action is requested (no DB worker on the host, so refused and shown). */
            panel.rows[Stage7Page.MODE].fireEvent();
            popup.ticks[0].fireEvent();
            check(!popup.isVisible() && panel.status.getText().equals("Settings unavailable - try again"), "choice applied " + panel.status.getText());
            /* The close button. */
            panel.rows[Stage7Page.MODE].fireEvent();
            popup.closer.fireEvent();
            check(!popup.isVisible() && Widget.focus == panel, "close button");
            /* 0.6.6: the popup has a stock container renderer, so its labels paint (0.6.5:
               LabelRenderer.initRoot NPE), and while it is open the page under it takes no
               touch: the screen dispatches to its children in order, page before popup. */
            check(popup.getRenderer() instanceof com.elektrobit.hmi.widgets.core.renderer.WidgetContainerRenderer, "popup renderer");
            boolean threw = false;
            try {
                com.elektrobit.hmi.widgets.core.WidgetContainer bareBox = new com.elektrobit.hmi.widgets.core.WidgetContainer(0, 0, 10, 10);
                Label inner = new Label(0, 0, 5, 5);
                inner.setRenderer(new com.elektrobit.hmi.widgets.core.renderer.LabelRenderer(inner));
                bareBox.add(inner);
                bareBox.paint();
            } catch (NullPointerException expected) { threw = true; }
            check(threw, "stub: a label under a container without renderer fails to paint");
            panel.paint();
            Stage7Page.Row modeRow = panel.rows[Stage7Page.MODE];
            int tx = 319 + 300, ty = 50 + modeRow.getY() + 60;
            check(modeRow.getY() + 120 <= 360 && ty > 20 + 59 && ty < 20 + 59 + 3 * 68, "tap point over page row and popup choice");
            tap(root, tx, ty);
            check(popup.open && popup.isVisible(), "tap on the page row opens the popup");
            popup.paint();
            panel.paint();
            tap(root, tx, ty);
            check(!popup.open && !popup.isVisible() && Widget.focus == panel, "tap over the open popup reaches the popup, not the page");
            panel.rows[Stage7Page.MODE].fireEvent();
            GestureEvent drag = new GestureEvent();
            root.touchScreenMoved(drag, tx, ty);
            root.touchScreenFlicked(drag, tx, ty);
            check(popup.open, "drag over the open popup leaves the page alone");
            popup.close(true);
            /* Leaving the screen with the popup open closes both. */
            panel.rows[Stage7Page.MODE].fireEvent();
            Stage7Page.leaving(root);
            check(!panel.open && !popup.isVisible() && list.isVisible() && car.isVisible() && !panel.status.isVisible(), "leaving");
            profile(-1);

            /* Back key and item; reopen shows the state file. */
            entry.fireEvent();
            check(Stage7Page.back(root, new KeyEvent(15), true) && !panel.open && list.isVisible(), "back key");
            Stage6Settings.write(state.getPath(), "vehicle=0\neap=1\nmotion=1\nzoom=1\ntbt=1\n");
            entry.fireEvent();
            check(!panel.rows[5].tick.isChecked() && panel.rows[6].tick.isChecked() && panel.rows[7].tick.isChecked()
                && panel.rows[8].tick.isChecked() && panel.rows[9].tick.isChecked(), "reopen shows state");
            panel.rows[11].fireEvent();
            check(!panel.open && list.isVisible() && Widget.focus == list
                && ((Label)Stage7Page.find(root, "screenTitleLabel")).getText().equals("Car settings"), "back item closes");
            /* A failed write is shown in the title bar status; reopening clears it. */
            entry.fireEvent();
            Stage7Page.Flags.requestPath = new File(dir, "missing/req").getPath();
            panel.rows[5].fireEvent();
            check(panel.status.getText().equals("Switch not saved - try again") && !panel.rows[5].tick.isChecked(), "failure shown");
            Stage7Page.Flags.requestPath = request.getPath();
            Stage7Page.leaving(root);
            entry.fireEvent();
            check(panel.status.getText().equals("Database not loaded"), "failure cleared");
            Stage7Page.leaving(root);

            /* Languages: the PCM language picks the column; others fall back to English. */
            String[][] lang = {
                { "zh", "CN", "CarPlay 设置", "车辆数据", "车辆 App", "运动数据", "地图缩放", "转向提示", "续航和油量 · 重连后生效", "仪表盘地图", "在仪表盘显示地图", "让地图定位更稳定 · 重连后生效" },
                { "zh", "TW", "CarPlay 設定", "車輛資料", "車輛 App", "運動資料", "地圖縮放", "轉向提示", "續航和油量 · 重連後生效", "儀錶板地圖", "在儀錶板顯示地圖", "讓地圖定位更穩定 · 重連後生效" },
                { "de", "DE", "CarPlay-Einstellungen", "Fahrzeugdaten", "Fahrzeug-App", "Bewegungsdaten", "Kartenzoom", "Abbiegehinweise", "Tank, Reichweite · neu verbinden", "Kombi-Karte", "Karte im Kombi anzeigen", "Ruhigere Karte · neu verbinden" },
                { "fr", "CA", "Réglages CarPlay", "Données du véhicule", "App du véhicule", "Données de mouvement", "Zoom de la carte", "Guidage", "Autonomie · reconnexion", "Carte au combiné", "Afficher la carte au combiné", "Carte plus stable · reconnexion" },
                { "it", "IT", "Impostazioni CarPlay", "Dati del veicolo", "App del veicolo", "Dati di movimento", "Zoom mappa", "Indicazioni di svolta", "Autonomia, carburante · ricollega", "Mappa nel quadro", "Mostra la mappa nel quadro", "Mappa più stabile · ricollega" },
                { "es", "MX", "Ajustes de CarPlay", "Datos del vehículo", "App del vehículo", "Datos de movimiento", "Zoom del mapa", "Indicaciones de giro", "Autonomía, gasolina · reconectar", "Mapa en el cuadro", "Mostrar el mapa en el cuadro", "Mapa más estable · reconectar" },
                { "ja", "JP", "CarPlay settings", "Vehicle data", "Car app", "Motion data", "Map zoom", "Turn guidance", "Range and fuel · after reconnect", "Cluster map", "Show the map in the cluster", "Steadier map · after reconnect" },
            };
            for (int k = 0; k < lang.length; k++) {
                locale(new java.util.Locale(lang[k][0], lang[k][1]));
                try {
                    ScreenWidget r = stock();
                    Stage7Page.decorate(r, "add\n");
                    r.connectTree();
                    Stage7Page.Entry e = (Stage7Page.Entry)((ListMenu)Stage7Page.find(r, "listMenu")).getChildren().get(4);
                    e.fireEvent();
                    String tag = lang[k][0] + "-" + lang[k][1];
                    check(((Label)Stage7Page.find(r, "screenTitleLabel")).getText().equals(lang[k][2]), tag + " title");
                    for (int i = 0; i < 5; i++) check(e.panel.rows[5 + i].text.getText().equals(lang[k][3 + i]), tag + " " + i);
                    check(e.panel.rows[5].subtitle().equals(lang[k][8]) && e.panel.rows[Stage7Page.CLUSTER].text.getText().equals(lang[k][9])
                        && e.panel.labels.t("Show the map in the cluster").equals(lang[k][10])
                        && e.panel.rows[7].subtitle().equals(lang[k][11]), tag + " note");
                    Stage7Page.leaving(r);
                } finally {
                    locale(null);
                }
            }
            masks();
            cockpit(images, art, dir);

            /* Every string has all seven languages; "Tap to change" is gone (0.6.2). */
            for (int i = 0; i < Stage7Page.Text.S.length; i++) {
                check(Stage7Page.Text.S[i].length == 7, "columns " + Stage7Page.Text.S[i][0]);
                for (int c = 0; c < 7; c++) check(Stage7Page.Text.S[i][c].length() > 0, "empty " + Stage7Page.Text.S[i][0]);
                check(!Stage7Page.Text.S[i][0].equals("Tap to change"), "Tap to change row");
            }
        } finally {
            File[] files = dir.listFiles();
            for (int i = 0; files != null && i < files.length; i++) files[i].delete();
            dir.delete();
        }
        System.out.println("Stage7FlagsTest: ok (defaults vehicle=1 eap=0 motion=1 zoom=1 tbt=1, request merge/apply/expiry, "
            + "write failure, B1 layout beside the car picture with stock checkboxes, cluster view popup (choices, Back, close, "
            + "leave), title bar status, Back key and item, reopen, en/de/fr/it/es/zh-CN/zh-TW strings; cockpit shown, hidden, "
            + "restored, fallbacks; dial preview follows the view and the cluster switch; 0.6.9 Cluster display row and popup, "
            + "row and entry subtitles as two plain labels, set before and after connect, heights 42/90 and 72/120 as the stock MultiLine)");
    }
}
