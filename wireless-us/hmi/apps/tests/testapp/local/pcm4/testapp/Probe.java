/*
 * Test app for Pcm4acAppsTest (never shipped). GPL-3.0-only.
 */
package local.pcm4.testapp;

import local.pcm4.api.App;
import local.pcm4.api.Host;
import local.pcm4.api.Input;
import local.pcm4.api.Log;
import local.pcm4.api.Settings;
import local.pcm4.api.Surface;
import local.pcm4.api.Vehicle;

/** Behaviour by the "mode" setting: good, throw (in onShow), sleep (in onShow), hog (keeps a thread stuck). */
public final class Probe implements App, Input, Vehicle.Listener {
    /** A 1x1 PNG (RGB, black). */
    static final byte[] PNG = {
        (byte)0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A, 0, 0, 0, 0x0D, 'I', 'H', 'D', 'R', 0, 0, 0, 1, 0, 0, 0, 1, 8, 2, 0, 0, 0,
        (byte)0x90, 0x77, 0x53, (byte)0xDE, 0, 0, 0, 0x0C, 'I', 'D', 'A', 'T', 0x08, (byte)0xD7, 0x63, 0x60, 0x60, 0x60, 0, 0, 0,
        4, 0, 1, 0x27, 0x34, 0x27, 0x0A, 0, 0, 0, 0, 'I', 'E', 'N', 'D', (byte)0xAE, 0x42, 0x60, (byte)0x82 };

    private Host host;
    private Surface surface;
    private int label, touches;

    public void start(Host h) throws Exception {
        host = h;
        String isolated;
        try {
            Class.forName("local.pcm4.Pcm4acApps");
            isolated = "core visible";
        } catch (ClassNotFoundException expected) {
            isolated = "isolated";
        }
        h.log().log(Log.INFO, isolated + " level " + h.level() + " vin WP0ZZZ95ZKLB12345 mac 00:11:22:33:44:55");
        if (h.has(Host.STORAGE)) h.storage().write("started", new byte[] { 1 });
    }

    public void onShow(Surface s) throws Exception {
        String mode = host.settings().get("mode");
        if ("throw".equals(mode)) throw new IllegalStateException("test throw");
        if ("sleep".equals(mode)) Thread.sleep(60000L);
        surface = s;
        s.setTitle("Probe");
        s.addPicture(60, 50, 100, 100, PNG);
        label = s.addText(100, 200, 300, 40, Surface.NORMAL, Surface.LEFT, Surface.WHITE, "hello\u0001");
        s.setInput(this);
        s.commit();
        if (host.has(Host.VEHICLE)) host.vehicle().listen(this, 4);
    }

    public void onHide() {
        surface = null;
    }

    public void stop() {
        host.log().log(Log.INFO, "stop");
    }

    public void touch(int action, int x, int y) {
        if (surface == null || action != RELEASE) return;
        touches++;
        surface.setText(label, "touch " + touches + " " + x + "," + y);
        surface.commit();
        if (host.has(Host.STORAGE)) host.storage().write("touches", new byte[] { (byte)touches });
    }

    public void turn(int steps) { }

    public void changed() {
        if (surface == null) return;
        Vehicle v = host.vehicle();
        if (!v.valid(Vehicle.SPEED)) return;
        surface.setText(label, "speed " + Math.round(v.get(Vehicle.SPEED)));
        surface.commit();
    }

    /** Unused: keeps the Settings type in the jar's constant pool for the loader test. */
    static Class settingsType() { return Settings.class; }
}
