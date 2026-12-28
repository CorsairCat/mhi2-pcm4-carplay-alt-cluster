/*
 * PCM4 app framework core. GPL-3.0-only.
 */
package local.pcm4;

import java.util.ArrayList;
import java.util.Vector;

import com.elektrobit.hmi.widgets.core.Image;
import com.elektrobit.hmi.widgets.core.Label;
import com.elektrobit.hmi.widgets.core.Widget;
import com.elektrobit.hmi.widgets.core.WidgetContainer;
import com.elektrobit.hmi.widgets.core.renderer.ImageRenderer;
import com.elektrobit.hmi.widgets.core.renderer.LabelRenderer;
import com.elektrobit.hmi.widgets.core.renderer.WidgetContainerRenderer;
import com.elektrobit.hmi.widgets.manager.InitContext;
import de.audi.atip.hmi.event.GestureEvent;
import de.audi.atip.hmi.event.WheelButtonEvent;

/**
 * The app page (local.pcm4.api.Surface on screen), as the car app prototype's
 * view: a container 0,0 800x410, the last child of the CAR settings screen,
 * initialised with the screen's own InitContext. Under the app's items: our
 * own plain background (Pcm4acAppsPng, 0,50 800x360; the stock title bar
 * with its back arrow stays visible) and a core note ("Loading...").
 *
 * Every method runs on the HMI thread. The app's items live in one container
 * per session, removed when the page closes.
 */
final class Pcm4acAppsView extends WidgetContainer {
    static final String NAME = "pcm4ac-apps-view";
    /** Stock fonts (FontFactory): 16 = regular 20, 4 = regular 24, 17 = regular 26, 18 = regular 40. */
    static final int[] FONTS = { 16, 4, 17, 18 };
    static final int[] PX = { 20, 24, 26, 40 };
    static final int BACKGROUND = 0x0B0C0E;
    static final int[] NOTE_COLORS = { 0xFF9A9CA1, 0xFF9A9CA1, 0xFF9A9CA1 };

    final Pcm4acApps owner;
    final InitContext context;
    final Label note;
    Pcm4acAppsRunner runner;
    private WidgetContainer page;
    private Widget[] items = new Widget[Pcm4acAppsRunner.MAX_ITEMS];
    boolean open;

    private Pcm4acAppsView(Pcm4acApps owner, InitContext context, String background) {
        super(0, 0, 800, 410);
        this.owner = owner;
        this.context = context;
        setWidgetName(NAME);
        setRenderer(new WidgetContainerRenderer(this));
        Image back = new Image(0, 50, 800, 360);
        back.setWidgetName(NAME + "-back");
        back.setRenderer(new ImageRenderer(back));
        back.setResourceLocatorToURI(background);
        add(back);
        note = Pcm4acPage.label(100, 200, 600, 50, FONTS[1], 32, NOTE_COLORS);
        note.setHAlign(1);
        note.setTouchAreaMode(1);
        note.setText("");
        add(note);
        setVisible(false);
    }

    /** The view of a screen: added as its last child and initialised; removed again on a failure. */
    static Pcm4acAppsView build(Pcm4acApps owner, Widget root) throws Throwable {
        InitContext context = context(root);
        String background = Pcm4acAppsStore.pictures() + "/background.png";
        byte[] png = Pcm4acAppsPng.solid(800, 360, BACKGROUND);
        java.io.File dir = new java.io.File(Pcm4acAppsStore.pictures());
        if (!dir.isDirectory()) dir.mkdirs();
        byte[] have = Pcm4acAppsStore.readBytes(background, png.length + 1);
        if (have == null || !java.util.Arrays.equals(have, png)) Pcm4acAppsStore.write(background, png);
        Pcm4acAppsView view = new Pcm4acAppsView(owner, context, background);
        boolean added = false;
        try {
            root.add(view);
            added = true;
            view.init(context);
        } catch (Throwable failure) {
            if (added) try { root.remove(view); } catch (Throwable ignored) { }
            throw failure;
        }
        return view;
    }

    /** The connected screen's init context (Widget.initContext, protected). */
    static InitContext context(Widget root) throws Exception {
        java.lang.reflect.Field field = Widget.class.getDeclaredField("initContext");
        field.setAccessible(true);
        Object context = field.get(root);
        if (!(context instanceof InitContext)) throw new IllegalStateException("screen not connected");
        return (InitContext)context;
    }

    /** Shows the page for runner with a note; a new, empty item container. */
    void show(Pcm4acAppsRunner runner, String message) {
        dropPage();
        this.runner = runner;
        page = new WidgetContainer(0, 0, 800, 410);
        page.setWidgetName(NAME + "-page");
        page.setRenderer(new WidgetContainerRenderer(page));
        add(page);
        page.init(context);
        items = new Widget[Pcm4acAppsRunner.MAX_ITEMS];
        Pcm4acApps.topmost(this);
        note(message);
        setVisible(true);
        open = true;
        requestFocus();
        redraw();
    }

    void note(String message) {
        String m = message == null ? "" : message;
        if (!m.equals(note.getText())) {
            note.setText(m);
            note.setInvalid(true);
        }
    }

    void hide() {
        if (!open) return;
        open = false;
        setVisible(false);
        dropPage();
        runner = null;
        dropFocus();
    }

    private void dropPage() {
        if (page == null) return;
        try { remove(page); } catch (Throwable ignored) { }
        page = null;
        items = new Widget[Pcm4acAppsRunner.MAX_ITEMS];
    }

    /** Draws the ops of one commit (HMI thread). */
    void apply(Vector ops) {
        if (!open || page == null) return;
        note("");
        for (int i = 0; i < ops.size(); i++) {
            Pcm4acAppsRunner.Op op = (Pcm4acAppsRunner.Op)ops.elementAt(i);
            if (op.item < 0 || op.item >= items.length) continue;
            Widget w = items[op.item];
            switch (op.kind) {
                case Pcm4acAppsRunner.Op.TEXT: {
                    int s = op.size;
                    int baseline = (op.h + 3 * PX[s] / 4) / 2;
                    int[] colors = { op.color, op.color, op.color };
                    Label l = Pcm4acPage.label(op.x, op.y, op.w, op.h, FONTS[s], baseline, colors);
                    l.setHAlign(op.align);
                    l.setTouchAreaMode(1);
                    l.setText(op.text);
                    place(op.item, l, -1);
                    break;
                }
                case Pcm4acAppsRunner.Op.PICTURE:
                    place(op.item, picture(op.x, op.y, op.w, op.h, op.text, op.item), -1);
                    break;
                case Pcm4acAppsRunner.Op.SET_TEXT:
                    if (w instanceof Label && !op.text.equals(((Label)w).getText())) {
                        ((Label)w).setText(op.text);
                        w.setInvalid(true);
                    }
                    break;
                case Pcm4acAppsRunner.Op.SET_COLOR:
                    if (w instanceof Label && w.getRenderer() instanceof LabelRenderer) {
                        ((LabelRenderer)w.getRenderer()).setColors(new int[] { op.color, op.color, op.color });
                        w.setInvalid(true);
                    }
                    break;
                case Pcm4acAppsRunner.Op.SET_PICTURE:
                    if (w instanceof Image) {
                        // A new picture widget in the old one's place: no reliance on the
                        // renderer reloading a changed URI.
                        Image next = picture(w.getX(), w.getY(), w.getWidth(), w.getHeight(), op.text, op.item);
                        next.setVisible(w.isVisible());
                        int at = page.getChildren().indexOf(w);
                        try { page.remove(w); } catch (Throwable ignored) { }
                        place(op.item, next, at);
                    }
                    break;
                case Pcm4acAppsRunner.Op.VISIBLE:
                    if (w != null && w.isVisible() != op.on) {
                        w.setVisible(op.on);
                        w.setInvalid(true);
                    }
                    break;
            }
        }
        page.setInvalid(true);
        setInvalid(true);
        redraw();
    }

    private Image picture(int x, int y, int w, int h, String path, int item) {
        Image i = new Image(x, y, w, h);
        i.setWidgetName(NAME + "-" + item);
        i.setRenderer(new ImageRenderer(i));
        i.setResourceLocatorToURI(path);
        return i;
    }

    /** Adds w as item (at index at of the page, or last), initialised as the rest of the screen. */
    private void place(int item, Widget w, int at) {
        page.add(w);
        if (at >= 0) {
            ArrayList children = page.getChildren();
            if (children.remove(w)) children.add(Math.min(at, children.size()), w);
        }
        w.init(context);
        items[item] = w;
    }

    /** One frame (Widget.requestRedraw), as the settings page asks for one. */
    void redraw() {
        if (!open) return;
        try { if (getTerminalImpl() != null) requestRedraw(); }
        catch (Throwable failure) { Pcm4acApps.health("ERROR redraw " + Pcm4acPage.where(failure)); }
    }

    private void requestFocus() {
        try { requestDDSFocus(this, getDDSFocusPriority()); } catch (Throwable ignored) { }
    }

    private void dropFocus() {
        try { dropDDSFocus(this); } catch (Throwable ignored) { }
    }

    // Touch on the page goes to the app (input.touch); the page takes every touch inside it.
    public void touchScreenPressed(GestureEvent e, int x, int y) { if (runner != null) runner.touch(0, x, y); }
    public void touchScreenReleased(GestureEvent e, int x, int y) { if (runner != null) runner.touch(1, x, y); }
    public void touchScreenMoved(GestureEvent e, int x, int y) { if (runner != null) runner.touch(2, x, y); }
    public void touchScreenFlicked(GestureEvent e, int x, int y) { }

    /** The knob: forwarded when the stock focus manager delivers it here (not verified on a car: has(ROTARY) is false). */
    public void keyTurned(WheelButtonEvent e) {
        try {
            if (runner == null || e == null) return;
            int n = e.getClickCount();
            if (n <= 0) n = 1;
            runner.turn(e.getDirection() == WheelButtonEvent.LEFTTURN ? -n : n);
        } catch (Throwable ignored) { }
    }
}
