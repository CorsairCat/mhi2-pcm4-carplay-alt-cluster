package local.pcm4;

import java.io.File;
import com.elektrobit.hmi.widgets.core.*;
import de.audi.atip.hmi.event.GestureEvent;
import de.audi.atip.hmi.event.KeyEvent;

/**
 * Host test of the wireless Settings page (0.6.0 B1 layout: stock CAR settings
 * items beside the car picture, cluster view popup, status in the title bar)
 * and its wireless switches, on the widget stubs of make_stubs.py
 * (helper logic only; OEM rendering untested):
 * java local.pcm4.Pcm4acPageTest
 */
public final class Pcm4acPageTest {
    static void check(boolean ok, String what) {
        if (!ok) throw new AssertionError(what);
    }

    static String read(File f) throws Exception {
        return Pcm4acSettings.read(f.getPath(), 4096);
    }

    static void cluster(int c) throws Exception {
        java.lang.reflect.Field f = Pcm4acSettings.class.getDeclaredField("uiCluster");
        f.setAccessible(true);
        f.setInt(null, c);
    }

    static void profile(int p) throws Exception {
        java.lang.reflect.Field f = Pcm4acSettings.class.getDeclaredField("uiProfile");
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
    static String guard(FakeLastmode h) { lastmode = h; return Pcm4acPage.lastmodeGuard(); }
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
        System.arraycopy(Pcm4acPage.Cockpit.COCKPIT, 0, ids, 0, types);
        ids[types] = 1100203;
        ids[types + 1] = 600150;
        for (int i = 0; i < ids.length; i++) {
            File f = new File(images, (ids[i] / 100000) + "/" + ids[i] + ".png");
            f.getParentFile().mkdirs();
            Pcm4acSettings.write(f.getPath(), "x");
        }
    }

    static void delete(File f) {
        File[] files = f.listFiles();
        for (int i = 0; files != null && i < files.length; i++) delete(files[i]);
        f.delete();
    }

    static Pcm4acPage.Panel page(ScreenWidget root) throws Throwable {
        Pcm4acPage.decorate(root, "add\n");
        root.connectTree();
        return ((Pcm4acPage.Entry)((ListMenu)Pcm4acPage.find(root, "listMenu")).getChildren().get(4)).panel;
    }

    /** The visible dial preview as mask*3+mode, -1 for none (and at most one). */
    static void tap(Widget root, int x, int y) {
        GestureEvent e = new GestureEvent();
        root.touchScreenPressed(e, x, y);
        root.touchScreenReleased(new GestureEvent(), x, y);
    }
    static int preview(Pcm4acPage.Cockpit c) {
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
    static boolean hidden(Pcm4acPage.Cockpit c) {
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
        Pcm4acPage.Panel panel = page(root);
        Widget car = Pcm4acPage.find(root, "carImage");
        Pcm4acPage.Cockpit c = panel.cockpit;
        check(c != null && c.types == 21 && c.dial != null && Pcm4acPage.Cockpit.note.equals("cockpit 21 types"), "cockpit " + Pcm4acPage.Cockpit.note);
        java.util.ArrayList layers = c.layers();
        int masks = 0;
        for (int s = 0; s < Pcm4acPageArt.BOX.length; s++) {
            boolean used = false;
            for (int t = 0; t < 21; t++) used |= Pcm4acPage.Cockpit.mask(t) == s;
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
            check(w.getY() + w.getHeight() <= Pcm4acPage.Cockpit.BAR_TOP, "layer " + w.getWidgetName() + " ends above the bar");
        }
        Widget fadeLayer = Pcm4acPage.find(root, "gradientOverlay");
        check(Pcm4acPage.Cockpit.BAR_TOP == 410 && fadeLayer.getY() + fadeLayer.getHeight() <= 410, "stock fade ends at the bar");
        com.elektrobit.hmi.widgets.core.renderer.ImageRenderer r = (com.elektrobit.hmi.widgets.core.renderer.ImageRenderer)c.picture.getRenderer();
        check(r.ids.length == 21 && r.ids[0] == 1100157 && r.ids[20] == 1100398 && r.scaleMode == 0
            && r.getBitmapWidths()[20] == 598 && r.getBitmapHeights()[20] == 379, "cockpit bitmaps");
        /* 0.6.8: our own fade, exactly SettingsScreenFactory$60, right above the previews. */
        Image fade = c.fade[0];
        com.elektrobit.hmi.widgets.core.renderer.ImageRenderer fr = (com.elektrobit.hmi.widgets.core.renderer.ImageRenderer)fade.getRenderer();
        check(fade.getWidgetName().equals("pcm4ac-page-fade") && fade.getX() == 0 && fade.getY() == 50 && fade.getWidth() == 800
            && fade.getHeight() == 360 && fr.scaleMode == 1 && fr.scaleY == 360f && fr.ids.length == 1 && fr.ids[0] == 1100203
            && fr.getBitmapWidths()[0] == 800 && fr.getBitmapHeights()[0] == 1 && root.getChildren().size() == 10 + L
            && root.getChildren().indexOf(fade) == 1 + L, "own fade " + root.getChildren().indexOf(fade));
        /* 0.7.23: explicit depths keep the cockpit behind the page rows whatever the
         * attach order (default 10 in front; stock backgrounds 500 behind). */
        boolean previewsBehind = true;
        for (int i = 0; i < layers.size(); i++) {
            Widget w = (Widget)layers.get(i);
            if (w != c.picture && w != fade) previewsBehind &= w.getRenderer().getDepth() == Pcm4acPage.Cockpit.PREVIEW_DEPTH;
        }
        check(fr.getDepth() == 11 && r.getDepth() == 13 && Pcm4acPage.Cockpit.PREVIEW_DEPTH == 12 && previewsBehind
            && fr.getDepth() > 10 && r.getDepth() < 500, "cockpit depths fade 11, previews 12, picture 13");
        Widget carFade = Pcm4acPage.find(root, "gradientOverlay");
        check(c.carFade == carFade && carFade.isVisible() && !fade.isVisible(), "CAR fade untouched until shown");
        check(hidden(c) && car.isVisible(), "hidden until opened");
        /* The preview PNGs: written once, read back, loaded by file URI. */
        for (int s = 0; s < c.dial.length; s++)
            for (int m = 0; c.dial[s] != null && m < 3; m++) {
                int[] box = Pcm4acPageArt.BOX[s];
                check(c.dial[s][m].getX() == -58 + box[0] && c.dial[s][m].getY() == 62 + box[1]
                    && c.dial[s][m].getWidth() == box[2] && c.dial[s][m].getHeight() == box[3], "preview on its dial " + s + m);
                File f = new File(c.dial[s][m].uri);
                byte[] png = Pcm4acPageArt.png(s, m);
                check(f.getParentFile().equals(art) && Pcm4acPage.Cockpit.same(f.getPath(), png) && png[1] == 'P' && png[2] == 'N'
                    && png[3] == 'G' && c.dial[s][m].getRenderer() != null
                    && ((com.elektrobit.hmi.widgets.core.renderer.ImageRenderer)c.dial[s][m].getRenderer()).ids == null, "art " + s + m);
            }

        /* Open: stock picture hidden, cockpit + fade shown, the preview in the 911 right dial. */
        panel.show();
        check(!car.isVisible() && c.picture.isVisible() && c.shown, "cockpit shown");
        check(fade.isVisible() && !carFade.isVisible(), "exactly one gradient: ours");
        int k911 = Pcm4acPage.Cockpit.mask(5);
        check(preview(c) == k911 * 3 + 2, "both " + preview(c));
        Image d = c.dial[k911][2];
        int[] b911 = Pcm4acPageArt.BOX[k911];
        check(d.getX() == -58 + b911[0] && d.getY() == 62 + b911[1] && b911[0] > 150 && b911[0] + b911[2] < 205
            && b911[1] > 80 && b911[1] + b911[3] < 134, "911 dial position " + d.getX() + "," + d.getY());
        /* The preview follows the profile live. */
        profile(256 | 1);
        panel.refresh();
        check(preview(c) == k911 * 3 && panel.rows[Pcm4acPage.MODE].subtitle().equals("Map only"), "map");
        profile(256 | 2);
        panel.refresh();
        check(preview(c) == k911 * 3 + 1 && panel.rows[Pcm4acPage.MODE].subtitle().equals("Instructions only"), "instructions");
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
        panel.rows[Pcm4acPage.MODE].fireEvent();
        java.util.ArrayList kids = root.getChildren();
        check(panel.popup.isVisible() && c.picture.isVisible() && preview(c) == -1, "popup over the cockpit, no preview");
        check(kids.get(kids.size() - 1) == panel.popup && kids.contains(late) && panel.popup.getParent() == root, "popup topmost");
        panel.refresh();
        check(preview(c) == -1, "no preview on a refresh under the popup");
        panel.popup.closer.fireEvent();
        check(!panel.popup.open && preview(c) == k911 * 3 + 2, "preview back after the popup");
        root.remove(late);
        /* Close: everything of ours hidden, the stock picture back. */
        Pcm4acPage.leaving(root);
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
        check(Pcm4acPage.back(root, new KeyEvent(15), true) && car.isVisible() && hidden(c), "back restores");
        /* 0.8.0-rc3: Back and open again (no screen cleanup): nothing reloaded, same URIs. */
        int sets = c.dial[k911][2].uriSets;
        panel.show();
        check(c.reloaded == 0 && c.dial[k911][2].getResourceLocator() != null && c.dial[k911][2].uriSets == sets + 1
            && preview(c) == k911 * 3 + 2, "reopen without cleanup: nothing to reload");
        panel.close(false);
        /* Leaving the CAR screen: stock cleanup drops every image's locator; the cached
           screen comes back undecorated and the next open must set the previews again. */
        int previews = 0;
        for (int s = 0; s < c.dial.length; s++)
            for (int m = 0; c.dial[s] != null && m < 3; m++) {c.dial[s][m].cleanup(); previews++;}
        check(c.dial[k911][2].getResourceLocator() == null, "cleanup dropped the preview locator");
        panel.show();
        boolean back = true;
        for (int s = 0; s < c.dial.length; s++)
            for (int m = 0; c.dial[s] != null && m < 3; m++)
                back &= c.dial[s][m].getResourceLocator() != null && Pcm4acPage.Cockpit.path(s, m).equals(c.dial[s][m].uri);
        check(back && c.reloaded == previews && preview(c) == k911 * 3 + 2, "previews reloaded after cleanup " + c.reloaded + "/" + previews);
        String h = read(new File("/tmp/pcm4ac-page-health"));
        check(h.indexOf("cockpit type 5, previews reloaded " + previews + ", stock car hidden") >= 0, "open line carries the cockpit state");
        panel.close(false);
        h = read(new File("/tmp/pcm4ac-page-health"));
        int lines = 0;
        for (int i = h.indexOf('#'); i >= 0; i = h.indexOf("\n#", i + 1)) lines++;
        check(h.startsWith("PCM4PAGE1\n#") && h.endsWith("CLOSED CarPlay page\nEND1\n") && lines == Pcm4acPage.HEALTH_KEEP, "health keeps the last 8 lines: " + lines);
        /* A stock picture hidden by the screen itself stays hidden after the page. */
        car.setVisible(false);
        panel.show();
        panel.close(false);
        check(!car.isVisible(), "stock visibility kept");
        car.setVisible(true);

        /* A big dial (GT3 RS, 1100351 overlay) uses its own mask. */
        Image.carType = 13;
        panel.show();
        int big = Pcm4acPage.Cockpit.mask(13);
        check(big != k911 && preview(c) == big * 3 + 2 && c.dial[big][2].getX() == -58 + Pcm4acPageArt.BOX[big][0]
            && Pcm4acPageArt.BOX[big][2] > Pcm4acPageArt.BOX[k911][2], "large dial " + preview(c));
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
            Pcm4acPage.Panel p = page(stock());
            boolean ok = lengths[k] >= 16 && lengths[k] <= 22;
            check((p.cockpit != null) == ok && (!ok || p.cockpit.types == lengths[k]), "types " + lengths[k] + ": " + Pcm4acPage.Cockpit.note);
        }
        new File(images, "11/1100354.png").delete();
        carTypes = 17;
        check(page(stock()).cockpit == null && Pcm4acPage.Cockpit.note.equals("cockpit off: bitmap 1100354 absent"), "ER bitmap missing");
        carTypes = 16;
        check(page(stock()).cockpit != null, "CN without 1100354");
        /* Only the CAR page's strip (600150): our fade uses it. */
        new File(images, "11/1100203.png").delete();
        Pcm4acPage.Panel p = page(stock());
        check(p.cockpit != null && ((com.elektrobit.hmi.widgets.core.renderer.ImageRenderer)p.cockpit.fade[0].getRenderer()).ids[0] == 600150,
            "fade from 600150");
        new File(images, "6/600150.png").delete();
        ScreenWidget plain = stock();
        p = page(plain);
        check(p.cockpit == null && Pcm4acPage.Cockpit.note.equals("cockpit off: fade bitmaps absent")
            && plain.getChildren().size() == 10, "fade bitmap missing: stock tree (four popups)");
        p.show();
        check(Pcm4acPage.find(plain, "carImage").isVisible() && p.open && Pcm4acPage.find(plain, "gradientOverlay").isVisible()
            && Pcm4acPage.find(plain, "pcm4ac-page-fade") == null, "fade bitmap missing: stock picture, CAR fade untouched");
        p.close(false);
        files(images, 22);
        /* 0.6.8: no CAR gradient on the screen (a cached ref widget): cockpit with our fade. */
        ScreenWidget bare = stock();
        bare.remove(Pcm4acPage.find(bare, "gradientOverlay"));
        p = page(bare);
        check(p.cockpit != null && p.cockpit.carFade == null, "no CAR gradient: cockpit on");
        p.show();
        check(p.cockpit.shown && p.cockpit.fade[0].isVisible(), "no CAR gradient: own fade shown");
        p.close(false);
        check(!p.cockpit.fade[0].isVisible(), "no CAR gradient: own fade hidden on close");
        /* The preview cannot be written: cockpit without it. */
        carTypes = 21;
        Pcm4acPage.Cockpit.artDir = new File(dir, "missing/art").getPath();
        p = page(stock());
        check(p.cockpit != null && p.cockpit.dial == null && Pcm4acPage.Cockpit.note.endsWith("no dial preview"), "no art dir");
        p.show();
        check(p.cockpit.shown && p.cockpit.picture.isVisible(), "cockpit without preview");
        p.close(false);
        /* A wrong file in its place is rewritten. */
        Pcm4acPage.Cockpit.artDir = art.getPath();
        Pcm4acSettings.write(new File(art, "pcm4ac-page-dial-0-0.png").getPath(), "not a png");
        check(page(stock()).cockpit.dial != null && Pcm4acPage.Cockpit.same(new File(art, "pcm4ac-page-dial-0-0.png").getPath(),
            Pcm4acPageArt.png(0, 0)), "art rewritten");
        /* 0.6.7: the unit's j9 cannot rename (File.renameTo false). A ".new"
           directory beside every preview makes both a ".new" write and a
           rename from it impossible; the previews are written in place. */
        delete(art);
        art.mkdir();
        for (int s = 0; s < Pcm4acPageArt.BOX.length; s++)
            for (int m = 0; m < 3; m++) {
                File blocker = new File(art, "pcm4ac-page-dial-" + s + "-" + m + ".png.new");
                check(blocker.mkdir(), "blocker");
            }
        Pcm4acSettings.write(new File(art, "pcm4ac-page-dial-1-2.png").getPath(), "stale");
        p = page(stock());
        check(p.cockpit != null && p.cockpit.dial != null && Pcm4acPage.Cockpit.note.equals("cockpit 21 types"),
            "previews without rename: " + Pcm4acPage.Cockpit.note);
        for (int s = 0; s < Pcm4acPageArt.BOX.length; s++)
            for (int m = 0; p.cockpit.dial[s] != null && m < 3; m++) {
                check(Pcm4acPage.Cockpit.same(new File(art, "pcm4ac-page-dial-" + s + "-" + m + ".png").getPath(),
                    Pcm4acPageArt.png(s, m)), "preview in place " + s + m);
                File blocker = new File(art, "pcm4ac-page-dial-" + s + "-" + m + ".png.new");
                check(blocker.isDirectory() && blocker.list().length == 0, "no .new file " + s + m);
            }
        /* The test mode never touches the stock tree. */
        ScreenWidget untouched = stock();
        Pcm4acPage.decorate(untouched, "test\n");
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

    static Pcm4acPage.Panel panel(Pcm4acPage.Entry e) { return e.panel; }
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
        line.add(Pcm4acPage.label(0, 0, 438, 48, 1, 39, null));
        MultiLine m = new MultiLine(20, 0, 438, 72);
        com.elektrobit.hmi.widgets.core.renderer.MultiLineRenderer mr = new com.elektrobit.hmi.widgets.core.renderer.MultiLineRenderer(m);
        mr.setFonts(de.audi.tghu.system.hmi.porschehigh.FontFactory.getFonts(7)); m.setRenderer(mr);
        m.setLineSpacing(30); m.setMaxNumLines(2); m.setWrapMode(1);
        m.add(Pcm4acPage.label(0, 0, 438, 35, 7, 25, Pcm4acPage.INFO_COLORS));
        column.add(line); column.add(m); b.add(column); list.add(b);
        list.connectTree();
        m.setText(text);
        list.managePaint(); m.managePaint();
        return new Widget[]{b, m};
    }
    /** Busy (a UI request pending in the worker) or idle, through the real Pcm4acSettings state. */
    static void busy(boolean on, String result) throws Exception {
        java.lang.reflect.Field running = Pcm4acSettings.class.getDeclaredField("running");
        running.setAccessible(true);
        if (on) {
            java.lang.reflect.Constructor ec = Pcm4acSettings.Engine.class.getDeclaredConstructors()[0];
            ec.setAccessible(true);
            Object engine = ec.newInstance(new Object[]{null, null, "/nonexistent/", "/nonexistent/pcm4-db-", Boolean.TRUE});
            java.lang.reflect.Constructor c = Pcm4acSettings.class.getDeclaredConstructor(new Class[]{Pcm4acSettings.Engine.class});
            c.setAccessible(true);
            Object worker = c.newInstance(new Object[]{engine});
            java.lang.reflect.Field pending = Pcm4acSettings.class.getDeclaredField("uiPending");
            pending.setAccessible(true);
            pending.set(worker, "cluster-on");
            running.set(null, worker);
        } else running.set(null, null);
        java.lang.reflect.Field r = Pcm4acSettings.class.getDeclaredField("uiResult");
        r.setAccessible(true);
        r.set(null, result);
    }

    /** 0.6.7: the page stuck on "Saving" with greyed rows after the save had
     *  finished (emulator, 0.6.6): the worker's notify (one posted refresh)
     *  is lost. The bounded re-check un-greys it; no events when idle. */
    static void savingRecheck(Pcm4acPage.Panel panel) throws Throwable {
        Dispatcher d = new Dispatcher();
        de.audi.atip.hmi.HMIService saved = Widget.hmiService;
        final Dispatcher fd = d;
        Widget.hmiService = new de.audi.atip.hmi.HMIService() { public de.audi.atip.hmi.event.EventDispatcher getEventDispatcher() { return fd; } };
        try {
            profile(292);
            busy(true, "Saving settings...");
            panel.refresh();
            check(!panel.rows[Pcm4acPage.MODE].isEnabled() && panel.status.getText().equals("Saving settings..."), "greyed while saving");
            /* The worker finishes; its notify is posted and lost. */
            busy(false, "Settings saved");
            d.drop = 1;
            panel.changed();
            check(d.posts == 1 && d.queue.isEmpty(), "first refresh lost");
            long start = System.currentTimeMillis(), until = start + 3000;
            while (System.currentTimeMillis() < until && !panel.rows[Pcm4acPage.MODE].isEnabled()) { d.drain(); Thread.sleep(20); }
            long took = System.currentTimeMillis() - start;
            check(panel.rows[Pcm4acPage.MODE].isEnabled() && panel.status.getText().equals("Settings saved") && took <= 2000,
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
            Thread.sleep(Pcm4acPage.Panel.RECHECK_MS + 200);
            d.drain();
            int closed = d.posts;
            Thread.sleep(Pcm4acPage.Panel.RECHECK_MS * 2);
            d.drain();
            check(d.posts == closed, "no re-check after close");
            panel.open = true;
            busy(false, "Settings saved");
            panel.refresh();
            Thread.sleep(Pcm4acPage.Panel.RECHECK_MS + 200);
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
    static void redrawCheck(Pcm4acPage.Panel panel) throws Throwable {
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
        Pcm4acPage.Panel fresh = new Pcm4acPage.Panel(stockList, null);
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
        check(Pcm4acPageArt.TYPE_MASK.length == 22 && Pcm4acPageArt.SPANS.length == Pcm4acPageArt.BOX.length, "mask tables");
        for (int t = 0; t < 22; t++) {
            int k = Pcm4acPage.Cockpit.mask(t);
            check(k >= 0 && k < Pcm4acPageArt.BOX.length, "type mask " + t);
            int[] box = Pcm4acPageArt.BOX[k];
            check(box[1] + box[3] <= Pcm4acPage.Cockpit.SHOWN_H && box[0] + box[2] <= Pcm4acPage.Cockpit.W, "mask inside the shown cockpit " + t);
        }
        for (int k = 0; k < Pcm4acPageArt.BOX.length; k++) {
            int w = Pcm4acPageArt.BOX[k][2], h = Pcm4acPageArt.BOX[k][3];
            int[] sp = Pcm4acPageArt.SPANS[k];
            check(sp.length == 2 * h, "spans " + k);
            int inside = 0;
            for (int m = 0; m < 3; m++) {
                java.awt.image.BufferedImage im = javax.imageio.ImageIO.read(new java.io.ByteArrayInputStream(Pcm4acPageArt.png(k, m)));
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
        Pcm4acPage.Flags.statePath = state.getPath();
        Pcm4acPage.Flags.requestPath = request.getPath();
        File images = new File(dir, "images"), art = new File(dir, "art");
        check(art.mkdir(), "art dir");
        Pcm4acPage.Cockpit.imageRoot = images.getPath();   // absent until the cockpit tests
        Pcm4acPage.Cockpit.artDir = art.getPath();
        try {
            /* Parsing and defaults: vehicle on, eap off, motion on, cluster zoom on, cluster turn-by-turn on,
             * 0.8.4 Wi-Fi video bundling off. */
            boolean[] d = Pcm4acPage.Flags.parse(null);
            check(d[0] && !d[1] && d[2] && d[3] && d[4] && !d[5] && !d[6] && !d[7] && d.length == 8, "defaults");
            check(Pcm4acPage.Flags.KEYS[7].equals("spatial") && Pcm4acPage.SPATIAL == Pcm4acPage.FLAG_ROW + 7, "spatial key and row");
            check(Pcm4acPage.Flags.parse("spatial=1\n")[7] && !Pcm4acPage.Flags.parse("spatial=2\n")[7]
                && !Pcm4acPage.Flags.parse("spatialok=1\n")[7], "spatial parse");
            check(Pcm4acPage.Flags.spatialAvailable("early=0\nspatial=0\nspatialok=1\n") && !Pcm4acPage.Flags.spatialAvailable("spatial=1\nspatialok=0\n")
                && !Pcm4acPage.Flags.spatialAvailable(null) && !Pcm4acPage.Flags.spatialAvailable("xspatialok=1\n"), "spatial availability");
            check(Pcm4acPage.Flags.KEYS[6].equals("early") && Pcm4acPage.EARLY == Pcm4acPage.FLAG_ROW + 6, "early key and row");
            check(Pcm4acPage.Flags.parse("early=1\n")[6] && !Pcm4acPage.Flags.parse("early=2\n")[6], "early parse");
            check(Pcm4acPage.Flags.KEYS[5].equals("aggr") && Pcm4acPage.AGGR == Pcm4acPage.FLAG_ROW + 5, "aggr key and row");
            d = Pcm4acPage.Flags.parse("aggr=1\n");
            check(d[0] && !d[1] && d[2] && d[3] && d[4] && d[5], "aggr on");
            d = Pcm4acPage.Flags.parse("aggr=2\nvehicle=1\n");
            check(!d[5], "aggr odd value keeps off");
            check(Pcm4acPage.Flags.KEYS[3].equals("zoom") && Pcm4acPage.Flags.KEYS[4].equals("tbt"), "zoom, tbt keys");
            d = Pcm4acPage.Flags.parse("zoom=0\n");
            check(d[0] && !d[1] && d[2] && !d[3] && d[4], "zoom off");
            d = Pcm4acPage.Flags.parse("tbt=0\n");
            check(d[0] && !d[1] && d[2] && d[3] && !d[4], "tbt off");
            d = Pcm4acPage.Flags.parse("garbage\n=1\nvehicle=2\neap\n");
            check(d[0] && !d[1] && d[2], "garbage keeps defaults");
            d = Pcm4acPage.Flags.parse("vehicle=0\r\neap=1\nmotion=0\n");
            check(!d[0] && d[1] && !d[2], "parsed");
            d = Pcm4acPage.Flags.parse(" motion = 0 ");
            check(d[0] && !d[1] && !d[2], "partial");

            /* Requests: only the changed keys, atomically replaced, merged while pending. */
            Pcm4acPage.Flags f = new Pcm4acPage.Flags();
            boolean[] on = f.current(1000L);
            check(on[0] && !on[1] && on[2], "absent state = defaults");
            check(f.request(1, true, 1000L), "request");
            check(read(request).equals("eap=1\n") && !new File(request.getPath() + ".new").exists(), read(request));
            check(f.current(1001L)[1], "pending shown");
            check(f.request(2, false, 2000L) && read(request).equals("eap=1\nmotion=0\n"), "merged " + read(request));
            check(request.delete(), "keeper deletes request");
            Pcm4acSettings.write(state.getPath(), "vehicle=1\neap=1\nmotion=0\n");
            on = f.current(3000L);
            check(on[0] && on[1] && !on[2], "applied");
            check(f.request(0, false, 4000L) && read(request).equals("vehicle=0\n"), read(request));
            check(!f.current(10000L)[0], "waiting for keeper");
            check(request.delete(), "lost request");
            check(!f.current(10000L)[0], "within PENDING_MS");
            check(f.current(4000L + Pcm4acPage.Flags.PENDING_MS)[0], "expired: truth shown");
            Pcm4acPage.Flags.requestPath = new File(dir, "missing/req").getPath();
            check(!f.request(1, false, 20000L) && f.current(20001L)[1], "failed request");
            Pcm4acPage.Flags.requestPath = request.getPath();
            /* 0.7.9: the start wait (wait=15|10|5|1) rides on the same request. */
            /* 0.8.5-rc2: the default is 1 s (was 15 s). */
            check(Pcm4acPage.Flags.parseWait(null) == 1 && Pcm4acPage.Flags.parseWait("wait=5\n") == 5
                && Pcm4acPage.Flags.parseWait("tbt=1\nwait=10\n") == 10 && Pcm4acPage.Flags.parseWait("wait=7\n") == 1
                && Pcm4acPage.Flags.parseWait("wait=5;x\n") == 1 && Pcm4acPage.Flags.parseWait(" wait = 5 ") == 1
                && Pcm4acPage.Flags.parseWait("wait=15\n") == 15 && Pcm4acPage.Flags.parseWait("wait=0\n") == 1
                && Pcm4acPage.Flags.parse("wait=5\n")[0], "parse wait; switches ignore it");
            request.delete();
            Pcm4acPage.Flags g = new Pcm4acPage.Flags();
            Pcm4acSettings.write(state.getPath(), "vehicle=1\neap=0\nmotion=1\nzoom=1\ntbt=1\nwait=15\n");
            check(g.currentWait(30000L) == 15, "wait from state");
            check(g.requestWait(10, 30000L) && read(request).equals("wait=10\n"), "wait request " + read(request));
            check(g.currentWait(30001L) == 10, "wait pending shown");
            check(g.request(1, true, 30002L) && read(request).equals("eap=1\nwait=10\n"), "switch keeps wait " + read(request));
            check(request.delete(), "keeper takes it");
            Pcm4acSettings.write(state.getPath(), "vehicle=1\neap=1\nmotion=1\nzoom=1\ntbt=1\nwait=10\n");
            check(g.currentWait(31000L) == 10, "wait applied");
            check(g.requestWait(5, 32000L) && request.delete() && g.currentWait(32001L) == 5
                && g.currentWait(32000L + Pcm4acPage.Flags.PENDING_MS) == 10, "lost wait request expires");
            Pcm4acPage.Flags.requestPath = new File(dir, "missing/req").getPath();
            check(!g.requestWait(5, 60000L) && g.currentWait(60001L) == 10, "failed wait request");
            Pcm4acPage.Flags.requestPath = request.getPath();
            /* 0.7.18: the navigation start wait (navwait=20|10|5|3) rides on the same request. */
            check(Pcm4acPage.Flags.parseChoice(null, 1) == 20 && Pcm4acPage.Flags.parseChoice("navwait=3\n", 1) == 3
                && Pcm4acPage.Flags.parseChoice("wait=5\nnavwait=10\n", 1) == 10 && Pcm4acPage.Flags.parseChoice("navwait=1\n", 1) == 20
                && Pcm4acPage.Flags.parseChoice("wait=3\n", 1) == 20 && Pcm4acPage.Flags.parseWait("navwait=5\n") == 1
                && Pcm4acPage.Flags.parseChoice("navwait=3;x\n", 1) == 20 && Pcm4acPage.Flags.parse("navwait=5\n")[0], "parse navwait");
            request.delete();
            Pcm4acSettings.write(state.getPath(), "vehicle=1\neap=0\nmotion=1\nzoom=1\ntbt=1\nwait=15\nnavwait=20\n");
            Pcm4acPage.Flags nw = new Pcm4acPage.Flags();
            check(nw.currentChoice(1, 40000L) == 20 && nw.currentWait(40000L) == 15, "navwait from state");
            check(nw.requestChoice(1, 3, 40000L) && read(request).equals("navwait=3\n"), "navwait request " + read(request));
            check(nw.requestWait(5, 40001L) && read(request).equals("wait=5\nnavwait=3\n"), "both choices " + read(request));
            check(nw.request(0, false, 40002L) && read(request).equals("vehicle=0\nwait=5\nnavwait=3\n"), "switch keeps both " + read(request));
            check(nw.currentChoice(1, 40003L) == 3 && nw.currentWait(40003L) == 5, "both pending shown");
            check(request.delete(), "keeper takes both");
            Pcm4acSettings.write(state.getPath(), "vehicle=0\neap=0\nmotion=1\nzoom=1\ntbt=1\nwait=5\nnavwait=3\n");
            check(nw.currentChoice(1, 41000L) == 3, "navwait applied");
            Pcm4acPage.Flags.requestPath = new File(dir, "missing/req").getPath();
            check(!nw.requestChoice(1, 10, 60000L) && nw.currentChoice(1, 60001L) == 3, "failed navwait request");
            Pcm4acPage.Flags.requestPath = request.getPath();
            request.delete();

            /* The page: the stock list place, 3 items a page, stock item tree, Connect first (0.6.16, no Back item). */
            state.delete();
            profile(-1);
            cluster(-1);
            ScreenWidget root = stock();
            /* 0.6.5: decorate runs before the stock screen connects its widgets
             * (CarScreenFactory.createScreen): no MultiLine text may be set then. */
            Pcm4acPage.decorate(root, "add\n");
            check(read(new File("/tmp/pcm4ac-page-health")).indexOf("PASS CarPlay entry attached; entry-subtitle=1") >= 0, "attach health line");
            ListMenu list = (ListMenu)Pcm4acPage.find(root, "listMenu");
            {
                Pcm4acPage.Panel early = ((Pcm4acPage.Entry)list.getChildren().get(4)).panel;
                for (int i = 0; i < Pcm4acPage.ORDER.length; i++) {
                    Pcm4acPage.Row r = early.rows[Pcm4acPage.ORDER[i]];
                    /* 0.6.10: plain Labels, set before connect like the headings; no MultiLine. */
                    check(r.description.getTerminalImpl() == null && r.description.getClass() == WidgetContainer.class
                        && r.description.getChildren().size() == 2 && r.description.getChildren().get(0) == r.line1
                        && r.description.getChildren().get(1) == r.line2 && !r.descriptionFailed
                        && r.line1.getText().length() > 0,
                        "row subtitle labels carry text before connect " + i);
                }
                early.refresh();   // a refresh before connect stays harmless
                /* 0.6.11: the entry's subtitle is two plain Labels (no MultiLine),
                 * set before connect, one line: 42 tall in a 90 item. */
                Pcm4acPage.Entry first = (Pcm4acPage.Entry)list.getChildren().get(4);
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
                check(new Pcm4acPage.Text(java.util.Locale.SIMPLIFIED_CHINESE).t("Cluster map and options").equals("仪表盘地图和选项")
                    && new Pcm4acPage.Text(java.util.Locale.TRADITIONAL_CHINESE).t("Cluster map and options").equals("儀錶板地圖和選項")
                    && new Pcm4acPage.Text(java.util.Locale.JAPAN).t("Cluster map and options").equals("メーター地図とオプション")
                    && new Pcm4acPage.Text(new java.util.Locale("ja", "")).t("Settings saved").equals("設定を保存しました")
                    && new Pcm4acPage.Text(new java.util.Locale("ru", "RU")).t("Cluster map and options").equals("Карта на панели и опции")
                    && new Pcm4acPage.Text(new java.util.Locale("ru", "")).t("Settings saved").equals("Настройки сохранены")
                    && new Pcm4acPage.Text(new java.util.Locale("ru", "KZ")).t("Settings saved").equals("Настройки сохранены")
                    && new Pcm4acPage.Text(new java.util.Locale("ru", "RU")).result("ERROR write").equals("Не удалось сохранить")
                    && new Pcm4acPage.Text(java.util.Locale.US).result("ERROR write").equals("ERROR write")
                    && new Pcm4acPage.Text(new java.util.Locale("ru", "RU")).version(new String[]{"0.7.9", "alt-screen"}).equals("v0.7.9 · Проводной")
                    && new Pcm4acPage.Text(new java.util.Locale("ru", "RU")).version(new String[]{"0.7.9", "wireless"}).equals("v0.7.9 · Беспроводной")
                    && new Pcm4acPage.Text(new java.util.Locale("ru", "RU")).version(null).equals("Недоступно")
                    && new Pcm4acPage.Text(new java.util.Locale("ru", "RU")).pair(new int[]{Pcm4acPairWindow.OPEN, 95}).equals("Виден · 1:35 · нажмите: стоп")
                    && new Pcm4acPage.Text(new java.util.Locale("ru", "RU")).pair(new int[]{Pcm4acPairWindow.PAIRED, 0}).equals("Сопряжено – запуск CarPlay")
                    && new Pcm4acPage.Text(new java.util.Locale("ru", "RU")).modeName(0).equals("Только карта")
                    && new Pcm4acPage.Text(new java.util.Locale("ru", "RU")).modeName(1).equals("Только подсказки")
                    && new Pcm4acPage.Text(new java.util.Locale("ru", "RU")).modeName(2).equals("Карта и подсказки")
                    && new Pcm4acPage.Text(new java.util.Locale("ru", "RU")).profileName(0).equals("Стандарт")
                    && new Pcm4acPage.Text(new java.util.Locale("ru", "RU")).profileName(1).equals("Cayenne 958")
                    && !new Pcm4acPage.Text(java.util.Locale.GERMAN).t("Cluster map and options").startsWith("Cluster"),
                    "entry description strings");
                Pcm4acPage.Panel bare = new Pcm4acPage.Panel(new ListMenu(319, 50, 481, 360), null);
                check(bare.rows[Pcm4acPage.CLUSTER].subtitle().length() > 0, "unconnected Panel constructs, subtitles set");
                /* 0.6.10 empty subtitles on first entry: the subtitle is two plain
                 * Labels at the MultiLine's place and line positions; both carry
                 * the text before and after connect, and across paints. */
                Pcm4acPage.Row waiting = bare.rows[Pcm4acPage.SPEED];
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
                check(bare.subtitles().equals("17/17"), "subtitles count " + bare.subtitles());
                String w = Pcm4acPage.where(new NullPointerException());
                check(w.startsWith("java.lang.NullPointerException at local.pcm4.Pcm4acPageTest.main:"), "health frame " + w);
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
                check(failed.startsWith("LASTMODE ERROR java.lang.IllegalStateException at local.pcm4.Pcm4acPageTest$FakeLastmode.getLastmode:"), "error frame " + failed);
                check(guard(null).equals("LASTMODE keep: no handler"), "no handler");
                Widget.framework = null;
                check(Pcm4acPage.lastmodeGuard().equals("LASTMODE keep: no handler"), "no framework");
                lastmode = null;
                Widget.framework = saved;
            }
            root.connectTree();
            Widget car = Pcm4acPage.find(root, "carImage");
            Pcm4acPage.Entry entry = (Pcm4acPage.Entry)list.getChildren().get(4);
            root.managePaint();
            check(entry.subtitle().equals("Cluster map and options") && !entry.descriptionFailed
                && entry.getHeight() == 90, "entry subtitle after connect and paint");
            root.managePaint();
            check(entry.subtitle().equals("Cluster map and options") && entry.line1.isVisible(), "entry subtitle stays");
            {
                /* A subtitle that cannot be set: one health line, no exception, still opens. */
                Pcm4acPage.Entry broken = new Pcm4acPage.Entry(new Pcm4acPage.Panel(new ListMenu(319, 50, 481, 360), null));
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
                Pcm4acPage.Row r = panel(entry).rows[Pcm4acPage.ETA], next = panel(entry).rows[Pcm4acPage.FLAG_ROW + 3];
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
                Pcm4acPage.Row back = panel(entry).rows[Pcm4acPage.PAIR];
                back.describe("");
                check(back.description.getHeight() == none[1].getHeight() && back.getHeight() == none[0].getHeight(),
                    "empty subtitle = stock empty MultiLine item " + back.getHeight());
                panel(entry).refresh();
                check(one[1].getHeight() == 42 && one[0].getHeight() == 90 && two[1].getHeight() == 72 && two[0].getHeight() == 120
                    && Pcm4acPage.subtitleHeight(1) == 42 && Pcm4acPage.subtitleHeight(2) == 72, "stock heights 42/90, 72/120");
            }
            Pcm4acPage.Panel panel = entry.panel;
            check(panel.getX() == 319 && panel.getWidth() == 481 && panel.getChildren().size() == Pcm4acPage.ORDER.length, "list place");
            for (int i = 0; i < Pcm4acPage.ORDER.length; i++)
                check(panel.getChildren().get(i) == panel.rows[Pcm4acPage.ORDER[i]], "order " + i);
            check(panel.getChildren().get(0) == panel.rows[Pcm4acPage.PAIR] && Pcm4acPage.ORDER.length == 17
                && Pcm4acPage.ROWS == 17, "Connect Wireless CarPlay first, no Back item");
            check(panel.status.getParent() == Pcm4acPage.find(root, "titleBar") && panel.popup.getParent() == root, "status, popup attached");
            check(!panel.status.isVisible() && !panel.popup.isVisible(), "hidden until opened");
            de.audi.atip.base.IFrameworkAccess savedFramework = Widget.framework;
            locale(java.util.Locale.ENGLISH);
            FakeLastmode opened = new FakeLastmode();
            lastmode = opened;
            entry.fireEvent();
            entry.fireEvent();   // already open: no second guard call
            check(opened.lastmode == 40 && opened.sets == 1, "page open hands CAR to Home once");
            check(read(new File("/tmp/pcm4ac-page-health")).indexOf("OPEN CarPlay page; subtitles=17/17; entry-subtitle=1; LASTMODE 7->40") >= 0, "health line");
            lastmode = null; Widget.framework = savedFramework;
            check(panel.open && Widget.focus == panel && !list.isVisible() && car.isVisible() && panel.status.isVisible(), "open, car stays");
            savingRecheck(panel);
            redrawCheck(panel);
            /* No stock bitmap files: no cockpit, the 0.6.1 look, the stock tree as it was. */
            check(panel.cockpit == null && Pcm4acPage.Cockpit.note.startsWith("cockpit off: bitmap")
                && root.getChildren().size() == 10 && root.getChildren().get(1) == car, "no cockpit without bitmaps (four popups)");
            check(((Label)Pcm4acPage.find(root, "screenTitleLabel")).getText().equals("CarPlay settings"), "title");
            String[] names = { "Vehicle data", "Car app", "Motion data", "Map zoom", "Turn guidance", "Wi-Fi video bundling" };
            for (int i = 0; i < 6; i++) {
                Pcm4acPage.Row row = panel.rows[Pcm4acPage.FLAG_ROW + i];
                check(row.text.getText().equals(names[i]) && row.tick != null
                    && ((com.elektrobit.hmi.widgets.core.renderer.CheckBoxRenderer)row.tick.getRenderer()).ids[0] == 1083, names[i]);
            }
            check(panel.rows[5].subtitle().equals("Range and fuel · after reconnect")
                && panel.rows[6].subtitle().equals("Wireless only · after reconnect")
                && panel.rows[7].subtitle().equals("Steadier map · after reconnect")
                && panel.rows[9].subtitle().equals("Next turn and distance")
                && panel.rows[Pcm4acPage.CLUSTER].text.getText().equals("Cluster map")
                && panel.rows[Pcm4acPage.ETA].text.getText().equals("Arrival time")
                && panel.rows[8].subtitle().indexOf('\n') < 0, "descriptions");
            check(panel.rows[5].tick.isChecked() && !panel.rows[6].tick.isChecked() && panel.rows[7].tick.isChecked()
                && panel.rows[8].tick.isChecked() && panel.rows[9].tick.isChecked() && !panel.rows[Pcm4acPage.AGGR].tick.isChecked(), "defaults shown");
            check(panel.rows[Pcm4acPage.AGGR].subtitle().equals("Experimental · next hotspot start")
                && panel.rows[Pcm4acPage.AGGR].isEnabled(), "video bundling row");
            check(panel.rows[Pcm4acPage.EARLY].subtitle().equals("Experimental · next PCM start")
                && panel.rows[Pcm4acPage.EARLY].isEnabled() && !panel.rows[Pcm4acPage.EARLY].tick.isChecked(), "before navigation row");
            {
                int m = -1, a = -1, w = -1;
                for (int i = 0; i < Pcm4acPage.ORDER.length; i++) {
                    if (Pcm4acPage.ORDER[i] == Pcm4acPage.FLAG_ROW + 2) m = i;
                    if (Pcm4acPage.ORDER[i] == Pcm4acPage.AGGR) a = i;
                    if (Pcm4acPage.ORDER[i] == Pcm4acPage.WAIT) w = i;
                }
                check(a == m + 1 && w == a + 1, "video bundling after Motion data, before Wireless start wait");
                int n = -1, e = -1;
                for (int i = 0; i < Pcm4acPage.ORDER.length; i++) {
                    if (Pcm4acPage.ORDER[i] == Pcm4acPage.NAV_WAIT) n = i;
                    if (Pcm4acPage.ORDER[i] == Pcm4acPage.EARLY) e = i;
                }
                int sp = -1;
                for (int i = 0; i < Pcm4acPage.ORDER.length; i++) if (Pcm4acPage.ORDER[i] == Pcm4acPage.SPATIAL) sp = i;
                check(e == n + 1 && sp == e + 1 && sp == Pcm4acPage.ORDER.length - 2, "CarPlay before navigation after Navigation start wait, then Buffered music, before Version");
            }
            check(panel.rows.length == 17, "no status or hint items");
            /* Buffered music: off and not offered until the keeper reports the firmware as enabled. */
            Pcm4acPage.amplifierPath = new File(dir, "pcm4-amplifier").getPath();
            check(panel.rows[Pcm4acPage.SPATIAL].text.getText().equals("Buffered music")
                && panel.rows[Pcm4acPage.SPATIAL].subtitle().equals("Not available on this PCM version")
                && !panel.rows[Pcm4acPage.SPATIAL].isEnabled() && !panel.rows[Pcm4acPage.SPATIAL].tick.isChecked(), "spatial row without keeper support");
            // 0.7.7: the Version row, last, from the install record.
            check(Pcm4acPage.ORDER[Pcm4acPage.ORDER.length - 1] == Pcm4acPage.VERSION
                && panel.rows[Pcm4acPage.VERSION].tick == null, "version row last, no switch");
            {
                File rec = File.createTempFile("pcm4-installed-", "");
                Pcm4acPage.Text en = new Pcm4acPage.Text(java.util.Locale.ENGLISH);
                Pcm4acPage.Text zh = new Pcm4acPage.Text(java.util.Locale.SIMPLIFIED_CHINESE);
                java.io.FileOutputStream o = new java.io.FileOutputStream(rec);
                o.write("# Written by carplay.sh\nversion=0.7.7\nregion=mu1476\npackage=full\n".getBytes("US-ASCII")); o.close();
                check(en.version(Pcm4acPage.installed(rec.getPath())).equals("v0.7.7 · Wireless")
                    && zh.version(Pcm4acPage.installed(rec.getPath())).equals("v0.7.7 · 无线"), "version wireless");
                o = new java.io.FileOutputStream(rec);
                o.write("version=0.7.7\nregion=mu0815\npackage=trial\n".getBytes("US-ASCII")); o.close();
                check(en.version(Pcm4acPage.installed(rec.getPath())).equals("v0.7.7 · Wireless"), "version trial");
                o = new java.io.FileOutputStream(rec);
                o.write("version=0.7.7\nregion=mu1394\npackage=alt-screen\n".getBytes("US-ASCII")); o.close();
                check(en.version(Pcm4acPage.installed(rec.getPath())).equals("v0.7.7 · Wired"), "version wired");
                o = new java.io.FileOutputStream(rec);
                o.write("version=0.8.0-rc1\nregion=mu1476\npackage=full\n".getBytes("US-ASCII")); o.close();
                check(en.version(Pcm4acPage.installed(rec.getPath())).equals("v0.8.0-rc1 · Wireless"), "version release candidate");
                String[] badRc = {"0.8.0-rc", "0.8.0-rcx", "-rc1", "0.8.0-rc1-rc2", "0.8.0-beta1"};
                for (int i = 0; i < badRc.length; i++) {
                    o = new java.io.FileOutputStream(rec);
                    o.write(("version=" + badRc[i] + "\npackage=full\n").getBytes("US-ASCII")); o.close();
                    check(en.version(Pcm4acPage.installed(rec.getPath())).equals("Unavailable"), "version rejects " + badRc[i]);
                }
                o = new java.io.FileOutputStream(rec);
                o.write("version=0.7.7;rm\npackage=full\n".getBytes("US-ASCII")); o.close();
                check(en.version(Pcm4acPage.installed(rec.getPath())).equals("Unavailable"), "version rejects junk");
                rec.delete();
                check(en.version(Pcm4acPage.installed(rec.getPath())).equals("Unavailable"), "version without record");
                String status = panel.status.getText();
                panel.selected(Pcm4acPage.VERSION);
                check(panel.status.getText().equals(status), "version row does nothing");
            }
            /* 0.7.9: Wireless start wait, no switch; a popup with 15 / 10 / 5 / 1 s (1 s the default from 0.8.5-rc2). */
            {
                Pcm4acPage.Row wait = panel.rows[Pcm4acPage.WAIT];
                check(Pcm4acPage.ORDER[Pcm4acPage.ORDER.length - 5] == Pcm4acPage.WAIT && wait.tick == null
                    && wait.text.getText().equals("Wireless start wait"), "wait row place");
                request.delete(); state.delete();
                panel.record = null; panel.refresh();
                check(wait.subtitle().equals("1 s") && wait.isEnabled(), "wait default " + wait.subtitle());
                Pcm4acPage.Popup waits = panel.waits;
                check(waits.getParent() == root && !waits.isVisible(), "wait popup attached, hidden");
                wait.fireEvent();
                check(waits.open && waits.isVisible() && Widget.focus == waits.list && panel.shownPopup() == waits
                    && !panel.popup.open && !panel.profiles.open && !request.exists(), "wait popup open, nothing queued");
                check(waits.getX() == 5 && waits.getY() == 20 && waits.getWidth() == 790 && waits.getHeight() == 417, "wait popup geometry");
                check(waits.heading.getText().equals("Wireless start wait") && waits.names.length == 4
                    && waits.names[0].getText().equals("15 s") && waits.names[1].getText().equals("10 s")
                    && waits.names[2].getText().equals("5 s") && waits.names[3].getText().equals("1 s (default)"), "wait choices");
                check(waits.ticks[3].isChecked() && !waits.ticks[0].isChecked() && !waits.ticks[1].isChecked() && !waits.ticks[2].isChecked(), "1 ticked");
                {
                    java.util.ArrayList kids = root.getChildren();
                    check(kids.get(kids.size() - 1) == waits, "wait popup topmost");
                }
                check(Pcm4acPage.back(root, new KeyEvent(15), true) && !waits.isVisible() && panel.open && Widget.focus == panel
                    && !request.exists(), "back closes wait popup");
                wait.fireEvent();
                waits.choices[3].fireEvent();
                check(!waits.isVisible() && !request.exists(), "same wait: nothing queued");
                wait.fireEvent();
                waits.choices[0].fireEvent();
                check(!waits.isVisible() && Widget.focus == panel && read(request).equals("wait=15\n") && wait.subtitle().equals("15 s"), "choose 15 " + read(request));
                check(read(new File("/tmp/pcm4ac-page-health")).indexOf("QUEUED wait=15") >= 0, "wait health");
                wait.fireEvent();
                check(waits.ticks[0].isChecked() && !waits.ticks[3].isChecked(), "pending 15 ticked");
                waits.ticks[1].fireEvent();
                check(read(request).equals("wait=10\n") && wait.subtitle().equals("10 s"), "tick 10 " + read(request));
                wait.fireEvent();
                waits.closer.fireEvent();
                check(!waits.open && Widget.focus == panel && read(request).equals("wait=10\n"), "wait close button");
                wait.fireEvent();
                waits.choices[2].fireEvent();
                check(read(request).equals("wait=5\n") && wait.subtitle().equals("5 s"), "choose 5");
                wait.fireEvent();
                waits.choices[3].fireEvent();
                check(read(request).equals("wait=1\n") && wait.subtitle().equals("1 s"), "choose 1");
                check(new Pcm4acPage.Text(java.util.Locale.SIMPLIFIED_CHINESE).waitName(10).equals("10 秒")
                    && new Pcm4acPage.Text(java.util.Locale.SIMPLIFIED_CHINESE).waitName(1, true).equals("1 秒（默认）")
                    && new Pcm4acPage.Text(java.util.Locale.GERMAN).waitName(1, true).equals("1 s (Standard)")
                    && new Pcm4acPage.Text(java.util.Locale.GERMAN).waitName(5, true).equals("5 s")
                    && new Pcm4acPage.Text(new java.util.Locale("ru", "RU")).waitName(10).equals("10 с")
                    && new Pcm4acPage.Text(new java.util.Locale("ru", "RU")).waitName(1, true).equals("1 с (по умолч.)")
                    && new Pcm4acPage.Text(new java.util.Locale("ru", "RU")).waitName(5, true).equals("5 с"), "wait text");
                panel.record = new String[]{"0.7.9", "alt-screen"}; panel.refresh();
                check(wait.subtitle().equals("Wireless CarPlay not installed") && !wait.isEnabled(), "wired: no wait");
                check(panel.rows[Pcm4acPage.AGGR].subtitle().equals("Wireless CarPlay not installed")
                    && !panel.rows[Pcm4acPage.AGGR].isEnabled(), "wired: no video bundling");
                check(panel.rows[Pcm4acPage.EARLY].subtitle().equals("Wireless CarPlay not installed")
                    && !panel.rows[Pcm4acPage.EARLY].isEnabled(), "wired: no before navigation");
                check(panel.rows[Pcm4acPage.SPATIAL].subtitle().equals("Wireless CarPlay not installed")
                    && !panel.rows[Pcm4acPage.SPATIAL].isEnabled(), "wired: no spatial audio");
                panel.record = null; request.delete(); panel.refresh();
            }
            /* 0.7.18: Navigation start wait, after the start wait, before Version; a popup with 20 / 10 / 5 / 3 s. */
            {
                Pcm4acPage.Row nav = panel.rows[Pcm4acPage.NAV_WAIT];
                check(Pcm4acPage.ORDER[Pcm4acPage.ORDER.length - 4] == Pcm4acPage.NAV_WAIT
                    && Pcm4acPage.ORDER[Pcm4acPage.ORDER.length - 1] == Pcm4acPage.VERSION && nav.tick == null
                    && nav.text.getText().equals("Navigation start wait"), "nav wait row place");
                request.delete(); state.delete();
                panel.record = null; panel.refresh();
                check(nav.subtitle().equals("20 s · next start") && nav.isEnabled(), "nav wait default " + nav.subtitle());
                Pcm4acPage.Popup navs = panel.navWaits;
                check(navs.getParent() == root && !navs.isVisible() && navs != panel.waits, "nav wait popup attached, hidden");
                nav.fireEvent();
                check(navs.open && navs.isVisible() && Widget.focus == navs.list && panel.shownPopup() == navs
                    && !panel.waits.open && !panel.popup.open && !panel.profiles.open && !request.exists(), "nav wait popup open, nothing queued");
                check(navs.getX() == 5 && navs.getY() == 20 && navs.getWidth() == 790 && navs.getHeight() == 417, "nav wait popup geometry");
                check(navs.heading.getText().equals("Navigation start wait") && navs.names.length == 4
                    && navs.names[0].getText().equals("20 s (default)") && navs.names[1].getText().equals("10 s")
                    && navs.names[2].getText().equals("5 s") && navs.names[3].getText().equals("3 s"), "nav wait choices");
                check(navs.ticks[0].isChecked() && !navs.ticks[3].isChecked(), "20 ticked");
                {
                    java.util.ArrayList kids = root.getChildren();
                    check(kids.get(kids.size() - 1) == navs, "nav wait popup topmost");
                }
                check(Pcm4acPage.back(root, new KeyEvent(15), true) && !navs.isVisible() && panel.open && Widget.focus == panel
                    && !request.exists(), "back closes nav wait popup");
                nav.fireEvent();
                navs.choices[0].fireEvent();
                check(!navs.isVisible() && !request.exists(), "same nav wait: nothing queued");
                nav.fireEvent();
                navs.choices[3].fireEvent();
                check(!navs.isVisible() && Widget.focus == panel && read(request).equals("navwait=3\n")
                    && nav.subtitle().equals("3 s · next start") && panel.rows[Pcm4acPage.WAIT].subtitle().equals("1 s"), "choose 3 " + read(request));
                check(read(new File("/tmp/pcm4ac-page-health")).indexOf("QUEUED navwait=3") >= 0, "nav wait health");
                nav.fireEvent();
                check(navs.ticks[3].isChecked() && !navs.ticks[0].isChecked(), "pending 3 ticked");
                navs.closer.fireEvent();
                panel.rows[Pcm4acPage.WAIT].fireEvent();
                panel.waits.choices[2].fireEvent();
                check(read(request).equals("wait=5\nnavwait=3\n"), "wait and nav wait together " + read(request));
                nav.fireEvent();
                navs.choices[0].fireEvent();
                check(read(request).equals("wait=5\nnavwait=20\n") && nav.subtitle().equals("20 s · next start"), "choose 20 " + read(request));
                check(new Pcm4acPage.Text(java.util.Locale.SIMPLIFIED_CHINESE).navWaitName(3).equals("3 秒 · 下次启动生效")
                    && new Pcm4acPage.Text(java.util.Locale.SIMPLIFIED_CHINESE).choiceName(1, 20, true).equals("20 秒（默认）")
                    && new Pcm4acPage.Text(java.util.Locale.SIMPLIFIED_CHINESE).choiceName(1, 15, true).equals("15 秒")
                    && new Pcm4acPage.Text(java.util.Locale.JAPANESE).heading(Pcm4acPage.NAV_WAIT).equals("ナビ起動待ち"), "nav wait text");
                panel.record = new String[]{"0.7.18", "alt-screen"}; panel.refresh();
                check(nav.subtitle().equals("Wireless CarPlay not installed") && !nav.isEnabled(), "wired: no nav wait");
                panel.record = null; panel.refresh();
                /* Back to the defaults, so nothing stays pending for the switch taps below. */
                panel.rows[Pcm4acPage.WAIT].fireEvent();
                panel.waits.choices[3].fireEvent();
                check(read(request).equals("wait=1\nnavwait=20\n"), "defaults again " + read(request));
                request.delete(); state.delete(); panel.refresh();
                check(panel.flags.currentWait(System.currentTimeMillis()) == 1
                    && panel.flags.currentChoice(1, System.currentTimeMillis()) == 20, "nothing pending");
            }
            check(panel.rows[Pcm4acPage.MODE].tick == null && panel.rows[Pcm4acPage.PAIR].tick == null
                && panel.rows[Pcm4acPage.CLUSTER].tick != null && panel.rows[Pcm4acPage.SPEED].tick != null, "ticks");
            /* 0.6.16: Connect Wireless CarPlay; without the wireless runtime (no
             * pcm4ac-hmi-callback here) it says so and stays disabled; a tap opens nothing. */
            Pcm4acPage.Row pair = panel.rows[Pcm4acPage.PAIR];
            check(pair.text.getText().equals("Connect Wireless CarPlay")
                && pair.subtitle().equals("Wireless CarPlay not installed") && !pair.isEnabled(), "pair item " + pair.subtitle());
            pair.fireEvent();
            check(panel.open && Pcm4acPairWindow.view()[0] == Pcm4acPairWindow.UNAVAILABLE
                && read(new File("/tmp/pcm4ac-page-health")).indexOf("PAIR " + Pcm4acPairWindow.UNAVAILABLE) >= 0, "pair tap without wireless");
            for (int i = 0; i < Pcm4acPage.ORDER.length; i++)
                check(!panel.rows[Pcm4acPage.ORDER[i]].text.getText().startsWith("Back"), "no Back item " + i);
            /* 0.6.9 Cluster display row: third item, no tick, own popup. */
            check(panel.rows[Pcm4acPage.PROFILE].text.getText().equals("Cluster display") && Pcm4acPage.ORDER[3] == Pcm4acPage.PROFILE
                && panel.rows[Pcm4acPage.PROFILE].tick == null, "display row");
            check(panel.profiles.getParent() == root && !panel.profiles.isVisible(), "display popup attached, hidden");
            check(panel.rows[Pcm4acPage.PROFILE].subtitle().equals("Unavailable")
                && !panel.rows[Pcm4acPage.PROFILE].isEnabled(), "unknown cluster profile");
            panel.rows[Pcm4acPage.PROFILE].fireEvent();
            check(!panel.profiles.isVisible(), "no display popup without settings");
            /* Unknown profile: cluster view shows unavailable, the popup stays shut. */
            check(panel.rows[Pcm4acPage.MODE].subtitle().equals("Unavailable")
                && panel.rows[Pcm4acPage.CLUSTER].subtitle().equals("Settings not loaded - tap to load"), "unknown profile");
            panel.rows[Pcm4acPage.MODE].fireEvent();
            check(!panel.popup.isVisible(), "no popup without settings");
            check(panel.status.getText().equals("Database not loaded"), "status " + panel.status.getText());
            /* Switch taps: request written, switch shows it. */
            panel.rows[6].fireEvent();
            check(read(request).equals("eap=1\n") && panel.rows[6].tick.isChecked(), "eap tap " + read(request));
            panel.rows[7].tick.fireEvent();
            check(read(request).equals("eap=1\nmotion=0\n") && !panel.rows[7].tick.isChecked(), "motion tap");
            panel.rows[8].fireEvent();
            check(read(request).equals("eap=1\nmotion=0\nzoom=0\n") && !panel.rows[8].tick.isChecked(), "zoom tap");
            panel.rows[9].fireEvent();
            check(read(request).equals("eap=1\nmotion=0\nzoom=0\ntbt=0\n") && !panel.rows[9].tick.isChecked(), "tbt tap");
            panel.rows[Pcm4acPage.AGGR].fireEvent();
            check(read(request).equals("eap=1\nmotion=0\nzoom=0\ntbt=0\naggr=1\n") && panel.rows[Pcm4acPage.AGGR].tick.isChecked(), "aggr tap");
            panel.rows[Pcm4acPage.EARLY].fireEvent();
            check(read(request).equals("eap=1\nmotion=0\nzoom=0\ntbt=0\naggr=1\nearly=1\n") && panel.rows[Pcm4acPage.EARLY].tick.isChecked(), "early tap");
            request.delete();
            Pcm4acSettings.write(state.getPath(), "vehicle=1\neap=1\nmotion=0\nzoom=0\ntbt=0\naggr=1\nearly=1\n");
            panel.refresh();
            check(panel.rows[6].tick.isChecked() && !panel.rows[7].tick.isChecked() && !panel.rows[8].tick.isChecked()
                && !panel.rows[9].tick.isChecked() && panel.rows[Pcm4acPage.AGGR].tick.isChecked()
                && panel.rows[Pcm4acPage.EARLY].tick.isChecked(), "applied state shown");
            /* Buffered music: a press does nothing where it is not offered; with
             * spatialok=1 it queues spatial=1 and shows the applied state. */
            panel.rows[Pcm4acPage.SPATIAL].fireEvent();
            check(!request.exists() && !panel.rows[Pcm4acPage.SPATIAL].tick.isChecked(), "spatial press ignored when unavailable");
            Pcm4acSettings.write(state.getPath(), "vehicle=1\neap=1\nmotion=0\nzoom=0\ntbt=0\naggr=1\nearly=1\nspatial=0\nspatialok=1\n");
            panel.refresh();
            check(panel.rows[Pcm4acPage.SPATIAL].isEnabled() && !panel.rows[Pcm4acPage.SPATIAL].tick.isChecked()
                && panel.rows[Pcm4acPage.SPATIAL].subtitle().equals("Experimental · next CarPlay session"), "spatial row offered");
            check(new Pcm4acPage.Text(java.util.Locale.GERMAN).heading(Pcm4acPage.SPATIAL).equals("Gepufferte Musik")
                && new Pcm4acPage.Text(java.util.Locale.SIMPLIFIED_CHINESE).heading(Pcm4acPage.SPATIAL).equals("缓冲音乐"), "buffered music text");
            /* 0.8.6: BOSE (19) or Burmester (23) amplifier: the row names 5.1 Atmos;
             * any other amplifier, or none read, plain "Buffered music". */
            Pcm4acSettings.write(Pcm4acPage.amplifierPath, "19\n");
            panel.refresh();
            check(panel.rows[Pcm4acPage.SPATIAL].text.getText().equals("Buffered music (5.1 Atmos)")
                && new Pcm4acPage.Text(java.util.Locale.SIMPLIFIED_CHINESE).heading(Pcm4acPage.SPATIAL).equals("缓冲音乐（5.1 Atmos）"), "BOSE label");
            Pcm4acSettings.write(Pcm4acPage.amplifierPath, "23\n");
            check(Pcm4acPage.surroundAmplifier(), "Burmester label");
            Pcm4acSettings.write(Pcm4acPage.amplifierPath, "3\n");
            panel.refresh();
            check(panel.rows[Pcm4acPage.SPATIAL].text.getText().equals("Buffered music"), "standard sound: plain label");
            new File(Pcm4acPage.amplifierPath).delete();
            panel.rows[Pcm4acPage.SPATIAL].fireEvent();
            check(read(request).equals("spatial=1\n") && panel.rows[Pcm4acPage.SPATIAL].tick.isChecked(), "spatial tap");
            request.delete();
            Pcm4acSettings.write(state.getPath(), "vehicle=1\neap=1\nmotion=0\nzoom=0\ntbt=0\naggr=1\nearly=1\nspatial=1\nspatialok=1\n");
            panel.refresh();
            check(panel.rows[Pcm4acPage.SPATIAL].tick.isChecked(), "spatial applied state shown");
            Pcm4acSettings.write(state.getPath(), "vehicle=1\neap=1\nmotion=0\nzoom=0\ntbt=0\naggr=1\nearly=1\n");
            panel.refresh();

            /* 0.6.9 Cluster display popup: Standard / Cayenne 958, the saved choice ticked;
               choosing another queues the setting (no DB worker on the host: refused). */
            cluster(0);
            panel.refresh();
            check(panel.rows[Pcm4acPage.PROFILE].subtitle().equals("Standard · after reconnect")
                && panel.rows[Pcm4acPage.PROFILE].isEnabled(), "standard shown");
            panel.rows[Pcm4acPage.PROFILE].fireEvent();
            Pcm4acPage.Popup display = panel.profiles;
            check(display.open && display.isVisible() && Widget.focus == display.list && display.names.length == 2
                && display.heading.getText().equals("Cluster display") && display.names[0].getText().equals("Standard")
                && display.names[1].getText().equals("Cayenne 958") && display.ticks[0].isChecked() && !display.ticks[1].isChecked(), "display popup");
            check(display.getX() == 5 && display.getY() == 20 && display.getWidth() == 790 && display.getHeight() == 417, "display popup geometry");
            check(panel.shownPopup() == display && !panel.popup.open, "one popup");
            check(Pcm4acPage.back(root, new KeyEvent(15), true) && !display.isVisible() && panel.open && Widget.focus == panel, "back closes display popup");
            panel.rows[Pcm4acPage.PROFILE].fireEvent();
            display.choices[0].fireEvent();
            check(!display.isVisible(), "same display choice: nothing queued");
            panel.rows[Pcm4acPage.PROFILE].fireEvent();
            display.ticks[1].fireEvent();
            check(!display.isVisible() && panel.status.getText().equals("Settings unavailable - try again"), "cayenne requested " + panel.status.getText());
            check(!Pcm4acSettings.selectFromUi("cluster-profile-bogus"), "unknown action refused");
            cluster(1);
            panel.refresh();
            check(panel.rows[Pcm4acPage.PROFILE].subtitle().equals("Cayenne 958 · after reconnect"), "cayenne shown");
            panel.rows[Pcm4acPage.PROFILE].fireEvent();
            check(!display.ticks[0].isChecked() && display.ticks[1].isChecked(), "cayenne ticked");
            {
                java.util.ArrayList kids = root.getChildren();
                check(kids.get(kids.size() - 1) == display, "display popup topmost");
            }
            display.closer.fireEvent();
            check(!display.open && Widget.focus == panel, "display close button");
            check(new Pcm4acPage.Text(java.util.Locale.GERMAN).t("Saved - reconnect CarPlay to apply").equals("Gespeichert. CarPlay neu verbinden.")
                && new Pcm4acPage.Text(java.util.Locale.SIMPLIFIED_CHINESE).profileName(0).equals("标准")
                && new Pcm4acPage.Text(java.util.Locale.SIMPLIFIED_CHINESE).t("Cluster display").equals("仪表盘显示屏"), "display strings");
            cluster(-1);
            panel.uiRefused = false;
            panel.refresh();

            /* Cluster view popup (profile known: map + instructions = 0). */
            profile(256);
            panel.refresh();
            check(panel.rows[Pcm4acPage.MODE].subtitle().equals("Map + instructions"), "mode value, no Tap to change");
            check(panel.rows[Pcm4acPage.CLUSTER].tick.isChecked(), "cluster on");
            panel.rows[Pcm4acPage.MODE].fireEvent();
            Pcm4acPage.Popup popup = panel.popup;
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
            check(Pcm4acPage.back(root, new KeyEvent(15), true) && !popup.isVisible() && panel.open && Widget.focus == panel, "back closes popup");
            /* The same choice: nothing queued. */
            panel.rows[Pcm4acPage.MODE].fireEvent();
            popup.choices[2].fireEvent();
            check(!popup.isVisible() && panel.status.getText().equals("Database not loaded"), "same choice");
            /* Another choice: the action is requested (no DB worker on the host, so refused and shown). */
            panel.rows[Pcm4acPage.MODE].fireEvent();
            popup.ticks[0].fireEvent();
            check(!popup.isVisible() && panel.status.getText().equals("Settings unavailable - try again"), "choice applied " + panel.status.getText());
            /* The close button. */
            panel.rows[Pcm4acPage.MODE].fireEvent();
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
            Pcm4acPage.Row modeRow = panel.rows[Pcm4acPage.MODE];
            /* 0.6.16: Cluster view is the third item (Connect Wireless CarPlay first): tap its upper part. */
            int tx = 319 + 300, ty = 50 + modeRow.getY() + 30;
            check(modeRow.getY() + modeRow.getHeight() <= 360 && ty < 50 + modeRow.getY() + modeRow.getHeight()
                && ty > 20 + 59 && ty < 20 + 59 + 3 * 68, "tap point over page row and popup choice " + modeRow.getY() + "/" + modeRow.getHeight());
            tap(root, tx, ty);
            check(popup.open && popup.isVisible(), "tap on the page row opens the popup");
            popup.paint();
            panel.paint();
            tap(root, tx, ty);
            check(!popup.open && !popup.isVisible() && Widget.focus == panel, "tap over the open popup reaches the popup, not the page");
            panel.rows[Pcm4acPage.MODE].fireEvent();
            GestureEvent drag = new GestureEvent();
            root.touchScreenMoved(drag, tx, ty);
            root.touchScreenFlicked(drag, tx, ty);
            check(popup.open, "drag over the open popup leaves the page alone");
            popup.close(true);
            /* Leaving the screen with the popup open closes both. */
            panel.rows[Pcm4acPage.MODE].fireEvent();
            Pcm4acPage.leaving(root);
            check(!panel.open && !popup.isVisible() && list.isVisible() && car.isVisible() && !panel.status.isVisible(), "leaving");
            profile(-1);

            /* Back key; reopen shows the state file. */
            entry.fireEvent();
            check(Pcm4acPage.back(root, new KeyEvent(15), true) && !panel.open && list.isVisible(), "back key");
            Pcm4acSettings.write(state.getPath(), "vehicle=0\neap=1\nmotion=1\nzoom=1\ntbt=1\n");
            entry.fireEvent();
            check(!panel.rows[5].tick.isChecked() && panel.rows[6].tick.isChecked() && panel.rows[7].tick.isChecked()
                && panel.rows[8].tick.isChecked() && panel.rows[9].tick.isChecked(), "reopen shows state");
            /* 0.6.16: no Back item; the Back key closes and hands focus and title back. */
            check(Pcm4acPage.back(root, new KeyEvent(15), true), "back key (focus)");
            check(!panel.open && list.isVisible() && Widget.focus == list
                && ((Label)Pcm4acPage.find(root, "screenTitleLabel")).getText().equals("Car settings"), "back key closes");
            /* A failed write is shown in the title bar status; reopening clears it. */
            entry.fireEvent();
            Pcm4acPage.Flags.requestPath = new File(dir, "missing/req").getPath();
            panel.rows[5].fireEvent();
            check(panel.status.getText().equals("Switch not saved - try again") && !panel.rows[5].tick.isChecked(), "failure shown");
            Pcm4acPage.Flags.requestPath = request.getPath();
            Pcm4acPage.leaving(root);
            entry.fireEvent();
            check(panel.status.getText().equals("Database not loaded"), "failure cleared");
            Pcm4acPage.leaving(root);

            /* Languages: the PCM language picks the column; others fall back to English. */
            String[][] lang = {
                { "zh", "CN", "CarPlay 设置", "车辆数据", "车辆 App", "运动数据", "地图缩放", "转向提示", "续航和油量 · 重连后生效", "仪表盘地图", "在仪表盘显示地图", "让地图定位更稳定 · 重连后生效" },
                { "zh", "TW", "CarPlay 設定", "車輛資料", "車輛 App", "運動資料", "地圖縮放", "轉向提示", "續航和油量 · 重連後生效", "儀錶板地圖", "在儀錶板顯示地圖", "讓地圖定位更穩定 · 重連後生效" },
                { "de", "DE", "CarPlay-Einstellungen", "Fahrzeugdaten", "Fahrzeug-App", "Bewegungsdaten", "Kartenzoom", "Abbiegehinweise", "Tank, Reichweite · neu verbinden", "Kombi-Karte", "Karte im Kombi anzeigen", "Ruhigere Karte · neu verbinden" },
                { "fr", "CA", "Réglages CarPlay", "Données du véhicule", "App du véhicule", "Données de mouvement", "Zoom de la carte", "Guidage", "Autonomie · reconnexion", "Carte au combiné", "Afficher la carte au combiné", "Carte plus stable · reconnexion" },
                { "it", "IT", "Impostazioni CarPlay", "Dati del veicolo", "App del veicolo", "Dati di movimento", "Zoom mappa", "Indicazioni di svolta", "Autonomia, carburante · ricollega", "Mappa nel quadro", "Mostra la mappa nel quadro", "Mappa più stabile · ricollega" },
                { "es", "MX", "Ajustes de CarPlay", "Datos del vehículo", "App del vehículo", "Datos de movimiento", "Zoom del mapa", "Indicaciones de giro", "Autonomía, gasolina · reconectar", "Mapa en el cuadro", "Mostrar el mapa en el cuadro", "Mapa más estable · reconectar" },
                { "ja", "JP", "CarPlay 設定", "車両データ", "車両アプリ", "モーションデータ", "地図ズーム", "進路案内", "航続距離と燃料 · 再接続後", "メーター地図", "メーターに地図を表示", "地図位置を安定化 · 再接続後" },
                { "ru", "RU", "Настройки CarPlay", "Данные автомобиля", "Приложение авто", "Данные движения", "Масштаб карты", "Подсказки поворотов", "Запас хода, бак · переподключить", "Карта на панели", "Показать карту на панели", "Стабильнее карта · переподключить" },
                { "ko", "KR", "CarPlay settings", "Vehicle data", "Car app", "Motion data", "Map zoom", "Turn guidance", "Range and fuel · after reconnect", "Cluster map", "Show the map in the cluster", "Steadier map · after reconnect" },
            };
            for (int k = 0; k < lang.length; k++) {
                locale(new java.util.Locale(lang[k][0], lang[k][1]));
                try {
                    ScreenWidget r = stock();
                    Pcm4acPage.decorate(r, "add\n");
                    r.connectTree();
                    Pcm4acPage.Entry e = (Pcm4acPage.Entry)((ListMenu)Pcm4acPage.find(r, "listMenu")).getChildren().get(4);
                    e.fireEvent();
                    String tag = lang[k][0] + "-" + lang[k][1];
                    check(((Label)Pcm4acPage.find(r, "screenTitleLabel")).getText().equals(lang[k][2]), tag + " title");
                    for (int i = 0; i < 5; i++) check(e.panel.rows[5 + i].text.getText().equals(lang[k][3 + i]), tag + " " + i);
                    check(e.panel.rows[5].subtitle().equals(lang[k][8]) && e.panel.rows[Pcm4acPage.CLUSTER].text.getText().equals(lang[k][9])
                        && e.panel.labels.t("Show the map in the cluster").equals(lang[k][10])
                        && e.panel.rows[7].subtitle().equals(lang[k][11]), tag + " note");
                    Pcm4acPage.leaving(r);
                } finally {
                    locale(null);
                }
            }
            masks();
            cockpit(images, art, dir);

            /* Every string has all nine languages (0.7.5: ja; ru); "Tap to change" is gone (0.6.2). */
            for (int i = 0; i < Pcm4acPage.Text.S.length; i++) {
                check(Pcm4acPage.Text.S[i].length == 9, "columns " + Pcm4acPage.Text.S[i][0]);
                for (int c = 0; c < 9; c++) {
                    check(Pcm4acPage.Text.S[i][c].length() > 0, "empty " + Pcm4acPage.Text.S[i][0]);
                    if (Pcm4acPage.Text.S[i][0].indexOf("%s") >= 0) check(Pcm4acPage.Text.S[i][c].indexOf("%s") >= 0, "%s " + c);
                    if (Pcm4acPage.Text.S[i][0].indexOf("%t") >= 0) check(Pcm4acPage.Text.S[i][c].indexOf("%t") >= 0, "%t " + c);
                }
                check(!Pcm4acPage.Text.S[i][0].equals("Tap to change"), "Tap to change row");
            }
        } finally {
            File[] files = dir.listFiles();
            for (int i = 0; files != null && i < files.length; i++) files[i].delete();
            dir.delete();
        }
        System.out.println("Pcm4acPageTest: ok (defaults vehicle=1 eap=0 motion=1 zoom=1 tbt=1 aggr=0 early=0, request merge/apply/expiry, "
            + "write failure, B1 layout beside the car picture with stock checkboxes, cluster view popup (choices, Back, close, "
            + "leave), title bar status, Back key and item, reopen, en/de/fr/it/es/zh-CN/zh-TW/ja/ru strings; cockpit shown, hidden, "
            + "restored, fallbacks; dial preview follows the view and the cluster switch; 0.6.9 Cluster display row and popup, "
            + "row and entry subtitles as two plain labels, set before and after connect, heights 42/90 and 72/120 as the stock MultiLine)");
    }
}
