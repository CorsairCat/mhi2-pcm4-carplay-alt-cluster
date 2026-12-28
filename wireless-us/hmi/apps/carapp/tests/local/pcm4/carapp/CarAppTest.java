/*
 * Host test of the car app's formatting. GPL-3.0-only.
 */
package local.pcm4.carapp;

import local.pcm4.api.Vehicle;

/** java local.pcm4.carapp.CarAppTest */
public final class CarAppTest {
    static int checks;

    static void check(boolean ok, String what) {
        checks++;
        if (!ok) throw new AssertionError(what);
    }

    static float[] none() {
        float[] v = new float[Vehicle.COUNT];
        for (int i = 0; i < v.length; i++) v[i] = Float.NaN;
        return v;
    }

    public static void main(String[] args) {
        boolean[] metric = { false, false, false }, imperial = { true, true, true };
        CarApp.Shown s = CarApp.format(none(), metric);
        check(s.speed.equals("--") && s.gear.equals("--") && s.doors.equals("--") && s.lights.equals("--") && s.shift.equals(""), "nothing valid");
        float[] v = none();
        v[Vehicle.SPEED] = 100f; v[Vehicle.SELECTOR] = 1f; v[Vehicle.GEAR] = 4f; v[Vehicle.GEAR_RECOMMENDED] = 5f;
        v[Vehicle.RANGE] = 321.4f; v[Vehicle.OUTSIDE_TEMP] = -3.25f; v[Vehicle.CRUISE_ACTIVE] = 1f;
        v[Vehicle.DOOR_DRIVER] = 1f; v[Vehicle.DOOR_PASSENGER] = 0f; v[Vehicle.DOOR_REAR_LEFT] = 1f; v[Vehicle.HOOD] = 0f;
        v[Vehicle.LOW_BEAM] = 1f;
        s = CarApp.format(v, metric);
        check(s.speed.equals("100") && s.speedUnit.equals("km/h") && s.gear.equals("D 4") && s.shift.equals("5") && s.shiftUp, "drive " + s.key());
        check(s.range.equals("321 km") && s.temp.equals("-3.2 \u00b0C"), "range temp " + s.key());
        check(s.cruise.equals("active") && s.doors.equals("Open: driver, rear left") && s.hatch.equals("Closed \u00b7 --") && s.lights.equals("Low beam on"), "body " + s.key());
        s = CarApp.format(v, imperial);
        check(s.speed.equals("62") && s.speedUnit.equals("mph") && s.range.equals("200 mi") && s.temp.equals("26 \u00b0F"), "imperial " + s.key());
        v[Vehicle.SELECTOR] = 4f; v[Vehicle.DOOR_PASSENGER] = 1f;
        s = CarApp.format(v, metric);
        check(s.gear.equals("P") && s.shift.equals("") && s.doors.equals("3 doors open"), "park " + s.key());
        v = none(); v[Vehicle.STANDSTILL] = 1f; v[Vehicle.REVERSE] = 1f;
        s = CarApp.format(v, metric);
        check(s.speed.equals("0") && s.gear.equals("R"), "standstill reverse " + s.key());
        v = none(); v[Vehicle.SPEED] = 900f; v[Vehicle.RANGE] = 0.1f; v[Vehicle.GEAR] = 4.5f; v[Vehicle.SELECTOR] = 1f;
        s = CarApp.format(v, metric);
        check(s.speed.equals("--") && s.range.equals("--") && s.gear.equals("D"), "out of range " + s.key());
        System.out.println("CarAppTest PASS " + checks + " checks");
    }
}
