/*
 * PCM4 app framework, Host API level 1. GPL-3.0-only.
 */
package local.pcm4.api;

/**
 * Read-only car values, from what the PCM already receives. Nothing is sent to
 * the car. A value without a fresh source is not valid and get() returns NaN.
 */
public interface Vehicle {
    /** km/h */
    int SPEED = 0;
    /** engaged gear number (1..9) */
    int GEAR = 1;
    /** recommended gear number */
    int GEAR_RECOMMENDED = 2;
    /** 1 cruise control or ACC active, 0 off */
    int CRUISE_ACTIVE = 3;
    /** km */
    int RANGE = 4;
    /** degrees Celsius */
    int OUTSIDE_TEMP = 5;
    /** 1 standing still */
    int STANDSTILL = 6;
    /** 1 reverse engaged */
    int REVERSE = 7;
    /** selector: 1 D, 2 R, 3 N, 4 P */
    int SELECTOR = 8;
    /** 1 open, 0 closed */
    int DOOR_DRIVER = 9, DOOR_PASSENGER = 10, DOOR_REAR_LEFT = 11, DOOR_REAR_RIGHT = 12, HOOD = 13, TAILGATE = 14;
    /** 1 low beam on, 0 off */
    int LOW_BEAM = 15;
    int COUNT = 16;

    boolean valid(int signal);

    float get(int signal);

    /**
     * Calls listener.changed() on the app's thread when a value changes, at
     * most hz times a second (1..4), while the page is shown. null stops it.
     */
    void listen(Listener listener, int hz);

    interface Listener {
        void changed();
    }
}
