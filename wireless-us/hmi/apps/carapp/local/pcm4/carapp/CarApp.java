/*
 * PCM4 car app: the read-only driving page of the car app prototype on the
 * app framework (Host API level 1). GPL-3.0-only.
 */
package local.pcm4.carapp;

import java.io.ByteArrayOutputStream;
import java.io.InputStream;

import local.pcm4.api.App;
import local.pcm4.api.Host;
import local.pcm4.api.Log;
import local.pcm4.api.Settings;
import local.pcm4.api.Surface;
import local.pcm4.api.Vehicle;

/**
 * Speed, gear and shift hint, cruise state, range, outside temperature, doors,
 * hood and tailgate, low beam. Reads values only; sends nothing to the car.
 * Pictures are our own (tools/mk_art.py), carried in the jar.
 * Setting "units": auto (the PCM setting), metric or imperial.
 */
public final class CarApp implements App, Vehicle.Listener, Settings.Listener {
    static final String NONE = "--";
    static final String[] ART = { "back", "road", "panel", "sign", "chip-gear", "chip-shift", "up", "down" };
    static final int BACK = 0, ROAD = 1, PANEL = 2, SIGN = 3, CHIP_GEAR = 4, CHIP_SHIFT = 5, UP = 6, DOWN = 7;

    private Host host;
    private Vehicle vehicle;
    private Surface surface;
    private byte[][] art;
    private int speed, speedUnit, gear, shift, shiftChip, shiftUp, shiftDown, cruise, range, temp, doors, hatch, lights;
    private String shownKey = "";

    public void start(Host h) throws Exception {
        host = h;
        vehicle = h.vehicle();
        art = new byte[ART.length][];
        for (int i = 0; i < ART.length; i++) art[i] = resource("art/" + ART[i] + ".png");
        h.settings().listen(this);
        h.log().log(Log.INFO, "start level " + h.level());
    }

    public void onShow(Surface s) throws Exception {
        surface = s;
        shownKey = "";
        s.setTitle("");
        s.addPicture(0, 50, 800, 360, art[BACK]);
        s.addPicture(16, 61, 380, 338, art[ROAD]);
        s.addPicture(404, 61, 380, 338, art[PANEL]);
        // Title row (the stock back arrow ends at about x 60).
        speed = s.addText(62, 0, 84, 50, Surface.LARGE, Surface.RIGHT, Surface.WHITE, NONE);
        speedUnit = s.addText(152, 0, 62, 50, Surface.SMALL, Surface.LEFT, Surface.GREY, "km/h");
        s.addPicture(216, 1, 48, 48, art[SIGN]);
        s.addText(216, 1, 48, 48, Surface.SMALL, Surface.CENTER, Surface.GREY, NONE);
        s.addPicture(272, 3, 84, 44, art[CHIP_GEAR]);
        gear = s.addText(272, 3, 84, 44, Surface.NORMAL, Surface.CENTER, Surface.WHITE, NONE);
        shiftChip = s.addPicture(364, 3, 70, 44, art[CHIP_SHIFT]);
        shiftUp = s.addPicture(376, 15, 20, 20, art[UP]);
        shiftDown = s.addPicture(376, 15, 20, 20, art[DOWN]);
        shift = s.addText(398, 3, 28, 44, Surface.NORMAL, Surface.LEFT, Surface.WHITE, "");
        s.addText(530, 0, 110, 50, Surface.SMALL, Surface.RIGHT, Surface.GREY, "CRUISE");
        cruise = s.addText(648, 0, 136, 50, Surface.MEDIUM, Surface.RIGHT, Surface.WHITE, NONE);
        s.addText(28, 365, 300, 26, Surface.SMALL, Surface.LEFT, Surface.GREY, "Static picture");
        int px = 420, py = 61;
        s.addText(px, py + 10, 348, 28, Surface.SMALL, Surface.LEFT, Surface.GREY, "VEHICLE \u00b7 read-only");
        range = s.addText(px, py + 40, 176, 56, Surface.LARGE, Surface.LEFT, Surface.WHITE, NONE);
        temp = s.addText(px + 180, py + 40, 168, 56, Surface.LARGE, Surface.LEFT, Surface.WHITE, NONE);
        s.addText(px, py + 96, 176, 26, Surface.SMALL, Surface.LEFT, Surface.GREY, "Range");
        s.addText(px + 180, py + 96, 168, 26, Surface.SMALL, Surface.LEFT, Surface.GREY, "Outside");
        s.addText(px, py + 132, 348, 26, Surface.SMALL, Surface.LEFT, Surface.GREY, "Doors");
        doors = s.addText(px, py + 156, 348, 34, Surface.NORMAL, Surface.LEFT, Surface.WHITE, NONE);
        s.addText(px, py + 194, 348, 26, Surface.SMALL, Surface.LEFT, Surface.GREY, "Hood \u00b7 Tailgate");
        hatch = s.addText(px, py + 218, 348, 34, Surface.NORMAL, Surface.LEFT, Surface.WHITE, NONE);
        s.addText(px, py + 262, 90, 34, Surface.SMALL, Surface.LEFT, Surface.GREY, "Lights");
        lights = s.addText(px + 92, py + 262, 256, 34, Surface.NORMAL, Surface.LEFT, Surface.WHITE, NONE);
        s.addText(px, py + 304, 348, 26, Surface.SMALL, Surface.LEFT, Surface.GREY, "-- no data");
        s.setVisible(shiftChip, false);
        s.setVisible(shiftUp, false);
        s.setVisible(shiftDown, false);
        s.setVisible(shift, false);
        update();
        s.commit();
        vehicle.listen(this, 4);
    }

    public void onHide() {
        vehicle.listen(null, 1);
        surface = null;
    }

    public void stop() {
        host.log().log(Log.INFO, "stop");
    }

    public void changed() {
        if (surface == null) return;
        update();
        surface.commit();
    }

    public void changed(String key) {
        if (surface == null || !"units".equals(key)) return;
        shownKey = "";
        update();
        surface.commit();
    }

    /** Puts the current values on the page (no commit). */
    void update() {
        Shown s = format(read(), units());
        String key = s.key();
        if (key.equals(shownKey)) return;
        shownKey = key;
        surface.setText(speed, s.speed);
        surface.setText(speedUnit, s.speedUnit);
        surface.setText(gear, s.gear);
        surface.setText(cruise, s.cruise);
        surface.setText(range, s.range);
        surface.setText(temp, s.temp);
        surface.setText(doors, s.doors);
        surface.setText(hatch, s.hatch);
        surface.setText(lights, s.lights);
        boolean hint = s.shift.length() > 0;
        surface.setText(shift, s.shift);
        surface.setVisible(shiftChip, hint);
        surface.setVisible(shift, hint);
        surface.setVisible(shiftUp, hint && s.shiftUp);
        surface.setVisible(shiftDown, hint && !s.shiftUp);
    }

    /** speed, distance, temperature: true = imperial. */
    boolean[] units() {
        String u = host.settings().get("units");
        boolean[] r = new boolean[3];
        for (int i = 0; i < 3; i++)
            r[i] = "imperial".equals(u) || (!"metric".equals(u) && host.units(i) == Host.IMPERIAL);
        return r;
    }

    float[] read() {
        float[] v = new float[Vehicle.COUNT];
        for (int i = 0; i < v.length; i++) v[i] = vehicle.valid(i) ? vehicle.get(i) : Float.NaN;
        return v;
    }

    private byte[] resource(String name) throws Exception {
        InputStream in = getClass().getClassLoader().getResourceAsStream(name);
        if (in == null) throw new IllegalStateException("missing " + name);
        try {
            ByteArrayOutputStream out = new ByteArrayOutputStream();
            byte[] b = new byte[4096];
            int n;
            while ((n = in.read(b)) > 0) out.write(b, 0, n);
            return out.toByteArray();
        } finally {
            in.close();
        }
    }

    /* ---------------- pure formatting (host tested) ---------------- */

    static final class Shown {
        String speed = NONE, speedUnit = "km/h", gear = NONE, shift = "", cruise = NONE, range = NONE, temp = NONE,
            doors = NONE, hatch = NONE, lights = NONE;
        boolean shiftUp;

        String key() {
            return speed + '|' + speedUnit + '|' + gear + '|' + shift + (shiftUp ? '+' : '-') + '|' + cruise + '|' + range
                + '|' + temp + '|' + doors + '|' + hatch + '|' + lights;
        }
    }

    static boolean ok(float f) { return !Float.isNaN(f) && !Float.isInfinite(f); }

    /** v: a value per Vehicle signal, NaN when invalid; imperial: speed, distance, temperature. */
    static Shown format(float[] v, boolean[] imperial) {
        Shown s = new Shown();
        boolean mph = imperial[0], miles = imperial[1], fahrenheit = imperial[2];
        s.speedUnit = mph ? "mph" : "km/h";
        float kmh = -1f;
        if (ok(v[Vehicle.SPEED]) && v[Vehicle.SPEED] >= 0f && v[Vehicle.SPEED] <= 500f) kmh = v[Vehicle.SPEED];
        else if (ok(v[Vehicle.STANDSTILL]) && v[Vehicle.STANDSTILL] != 0f) kmh = 0f;
        if (kmh >= 0f) s.speed = String.valueOf(Math.round(mph ? kmh / 1.609344f : kmh));

        int gear = whole(v[Vehicle.GEAR]);
        int mode = ok(v[Vehicle.SELECTOR]) ? Math.round(v[Vehicle.SELECTOR]) : 0;
        boolean reverse = ok(v[Vehicle.REVERSE]) && v[Vehicle.REVERSE] != 0f;
        if (mode == 4) s.gear = "P";
        else if (mode == 2 || (mode == 0 && reverse)) s.gear = "R";
        else if (mode == 3) s.gear = "N";
        else if (mode == 1) s.gear = gear >= 1 && gear <= 9 ? "D " + gear : "D";
        int hint = whole(v[Vehicle.GEAR_RECOMMENDED]);
        if (mode == 1 && gear >= 1 && gear <= 9 && hint >= 1 && hint <= 9 && hint != gear) {
            s.shift = String.valueOf(hint);
            s.shiftUp = hint > gear;
        }
        if (ok(v[Vehicle.CRUISE_ACTIVE])) s.cruise = v[Vehicle.CRUISE_ACTIVE] != 0f ? "active" : "off";
        float km = v[Vehicle.RANGE];
        if (ok(km) && km >= 0.5f && km <= 5000f) s.range = Math.round(miles ? km / 1.609344f : km) + (miles ? " mi" : " km");
        float c = v[Vehicle.OUTSIDE_TEMP];
        if (ok(c) && c >= -60f && c <= 80f)
            s.temp = fahrenheit ? Math.round(c * 9f / 5f + 32f) + " \u00b0F" : oneDecimal(c) + " \u00b0C";
        String d = doorsText(v), h = hatchText(v);
        if (d != null) s.doors = d;
        if (h != null) s.hatch = h;
        float beam = v[Vehicle.LOW_BEAM];
        if (beam == 0f || beam == 1f) s.lights = beam == 1f ? "Low beam on" : "Low beam off";
        return s;
    }

    /** A float that is a whole number 0..99, else -1. */
    static int whole(float f) {
        if (!ok(f) || f < 0f || f > 99f) return -1;
        int n = Math.round(f);
        return Math.abs(f - n) < 0.01f ? n : -1;
    }

    static String oneDecimal(float value) {
        int t = Math.round(value * 10f), a = Math.abs(t);
        return (t < 0 ? "-" : "") + (a / 10) + "." + (a % 10);
    }

    static final String[] DOOR_NAMES = { "driver", "passenger", "rear left", "rear right" };

    /** "All closed", "Open: driver, rear left", "3 doors open"; null when no door state is known. */
    static String doorsText(float[] v) {
        int known = 0, open = 0;
        StringBuffer names = new StringBuffer();
        for (int i = 0; i < 4; i++) {
            float p = v[Vehicle.DOOR_DRIVER + i];
            if (p != 0f && p != 1f) continue;
            known++;
            if (p == 1f) {
                if (open++ > 0) names.append(", ");
                names.append(DOOR_NAMES[i]);
            }
        }
        if (known == 0) return null;
        if (open == 0) return "All closed";
        return open <= 2 ? "Open: " + names : open + " doors open";
    }

    /** "Closed · Closed" (hood, tailgate); null when neither is known. */
    static String hatchText(float[] v) {
        float hood = v[Vehicle.HOOD], boot = v[Vehicle.TAILGATE];
        boolean h = hood == 0f || hood == 1f, b = boot == 0f || boot == 1f;
        if (!h && !b) return null;
        return (h ? (hood == 1f ? "Open" : "Closed") : NONE) + " \u00b7 " + (b ? (boot == 1f ? "Open" : "Closed") : NONE);
    }
}
