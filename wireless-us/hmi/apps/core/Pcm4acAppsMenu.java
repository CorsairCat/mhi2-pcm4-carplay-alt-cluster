/*
 * PCM4 app framework core. GPL-3.0-only.
 */
package local.pcm4;

import java.util.Vector;

import com.elektrobit.hmi.widgets.core.Button;
import com.elektrobit.hmi.widgets.core.HGroup;
import com.elektrobit.hmi.widgets.core.Label;
import com.elektrobit.hmi.widgets.core.ListMenu;
import com.elektrobit.hmi.widgets.core.WidgetContainer;
import com.elektrobit.hmi.widgets.core.renderer.CheckBoxRenderer;
import com.elektrobit.hmi.widgets.core.renderer.GlowButtonRenderer;
import com.elektrobit.hmi.widgets.core.renderer.GroupButtonRenderer;
import com.elektrobit.hmi.widgets.core.renderer.HGroupRenderer;
import com.elektrobit.hmi.widgets.core.renderer.ListMenuRenderer;
import com.elektrobit.hmi.widgets.core.renderer.WidgetContainerRenderer;

/**
 * The Apps list, laid out as the settings page's choice popups (stock options
 * popup geometry and frame bitmaps 205-213, close button 394/489, list rows
 * 756x68). One row per installed app: name and state, and a stock checkbox
 * (1083/1084/1603/1604) that switches the app on or off; selecting the row
 * opens the app. Each setting the app declares follows its app as a row that
 * steps through its values. Built new each time the list opens (HMI thread).
 */
final class Pcm4acAppsMenu extends WidgetContainer {
    static final String NAME = "pcm4ac-apps-menu";
    static final int APP = 0, SETTING = 1, NOTE = 2;

    /** One list row. */
    static final class Item {
        final int kind;
        final String id, key, text;
        final boolean checked, live;
        Item(int kind, String id, String key, String text, boolean checked, boolean live) {
            this.kind = kind; this.id = id; this.key = key; this.text = text; this.checked = checked; this.live = live;
        }
    }

    final Pcm4acApps owner;
    final ListMenu list;
    final Label heading, status;
    final Item[] items;
    boolean open;

    Pcm4acAppsMenu(Pcm4acApps owner, String title, Vector rows) {
        super(5, 20, 790, 417);
        this.owner = owner;
        setWidgetName(NAME);
        setRenderer(new WidgetContainerRenderer(this));
        add(Pcm4acPage.Popup.image(212, 0, 0, 20, 60, 1, 1)); add(Pcm4acPage.Popup.image(211, 20, 0, 750, 60, 750, 1));
        add(Pcm4acPage.Popup.image(213, 770, 0, 20, 60, 1, 1));
        add(Pcm4acPage.Popup.image(209, 0, 60, 20, 327, 1, 163.5f)); add(Pcm4acPage.Popup.image(208, 20, 60, 750, 327, 750, 327));
        add(Pcm4acPage.Popup.image(210, 770, 60, 20, 327, 1, 163.5f));
        add(Pcm4acPage.Popup.image(206, 0, 387, 20, 30, 1, 1)); add(Pcm4acPage.Popup.image(205, 20, 387, 750, 30, 750, 1));
        add(Pcm4acPage.Popup.image(207, 770, 387, 20, 30, 1, 1));
        heading = Pcm4acPage.label(36, 10, 300, 50, 0, 35, null);
        heading.setText(title);
        add(heading);
        // Messages (memory, a stopped app), right-aligned in the header: stock info label style.
        status = Pcm4acPage.label(336, 14, 370, 40, 2, 28, Pcm4acPage.INFO_COLORS);
        status.setHAlign(2);
        status.setText("");
        add(status);
        Button closer = new Button(715, 15, 51, 43) {
            public void fireEvent() {
                try { Pcm4acAppsMenu.this.owner.closeMenu(true); }
                catch (Throwable failure) { Pcm4acApps.health("ERROR action " + Pcm4acPage.where(failure)); }
            }
        };
        closer.setLongPressTime(0);
        GlowButtonRenderer glow = new GlowButtonRenderer(closer);
        glow.setBitmapIds(new int[] { 394, 489 });
        glow.setBitmapWidths(new int[] { 51, 51 });
        glow.setBitmapHeights(new int[] { 43, 43 });
        closer.setRenderer(glow);
        add(closer);
        list = new ListMenu(17, 59, 756, 340);
        list.setElementsPerPage(5);
        ListMenuRenderer lr = new ListMenuRenderer(list);
        list.setRenderer(lr);
        lr.setBitmapIds(new int[] { 85, 419, 420, 421 });
        lr.setBitmapWidths(new int[] { 800, 1, 1, 1 });
        lr.setBitmapHeights(new int[] { 2, 1, 9, 9 });
        items = new Item[rows.size()];
        rows.copyInto(items);
        for (int i = 0; i < items.length; i++) list.add(row(items[i]));
        add(list);
        setVisible(false);
    }

    private Button row(final Item item) {
        Button row = new Button(0, 0, 756, 68) {
            public void fireEvent() {
                try { owner.selected(item); }
                catch (Throwable failure) { Pcm4acApps.health("ERROR action " + Pcm4acPage.where(failure)); }
            }
        };
        row.setLongPressTime(0);
        row.setRenderer(new GroupButtonRenderer(row));
        row.setEnabled(item.live);
        HGroup line = new HGroup(0, 0, 756, 68);
        line.setRenderer(new HGroupRenderer(line));
        boolean tick = item.kind == APP;
        line.setItemSpacing(tick ? new int[] { 21, 10, 19 } : new int[] { 61, 0 });
        Label name = Pcm4acPage.label(0, 0, tick ? 652 : 674, 68, 1, 50, item.kind == APP ? null : Pcm4acPage.INFO_COLORS);
        name.setButtonType(1);
        name.setTouchAreaMode(1);
        name.setText(item.text);
        line.add(name);
        if (tick) line.add(new Toggle(this, item));
        row.add(line);
        return row;
    }

    /** The stock checkbox (as Pcm4acPage.Tick): switches the app on or off. */
    static final class Toggle extends Button {
        final Pcm4acAppsMenu menu;
        final Item item;
        Toggle(Pcm4acAppsMenu menu, Item item) {
            super(0, 6, 54, 46);
            this.menu = menu;
            this.item = item;
            setLongPressTime(0);
            CheckBoxRenderer r = new CheckBoxRenderer(this);
            setRenderer(r);
            r.setBitmapIds(new int[] { 1083, 1084, 1603, 1604 });
            r.setBitmapWidths(new int[] { 45, 45, 45, 45 });
            r.setBitmapHeights(new int[] { 46, 46, 46, 46 });
            modelValue = item.checked ? CHOICE_VALUE_CHECKT : CHOICE_VALUE_UNCHECKT;
        }
        public void fireEvent() {
            try { menu.owner.toggle(item); }
            catch (Throwable failure) { Pcm4acApps.health("ERROR action " + Pcm4acPage.where(failure)); }
        }
    }

    void say(String message) {
        String m = message == null ? "" : message;
        if (!m.equals(status.getText())) {
            status.setText(m);
            status.setInvalid(true);
        }
    }

    void show(int priority) {
        open = true;
        Pcm4acApps.topmost(this);
        setVisible(true);
        list.resetScrollPos();
        list.alignToTop();
        list.updateItemPositions(true, 0, true, -1);
        try { requestDDSFocus(list, priority); } catch (Throwable ignored) { }
    }

    void close() {
        if (!open) return;
        open = false;
        setVisible(false);
        try { dropDDSFocus(list); } catch (Throwable ignored) { }
    }
}
