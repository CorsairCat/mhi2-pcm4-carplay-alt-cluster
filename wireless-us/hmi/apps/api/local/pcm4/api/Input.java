/*
 * PCM4 app framework, Host API level 1. GPL-3.0-only.
 */
package local.pcm4.api;

/** Input on the app's page, delivered on the app's thread. Coordinates are surface pixels. */
public interface Input {
    int PRESS = 0, RELEASE = 1, MOVE = 2;

    void touch(int action, int x, int y);

    /** Rotary knob: steps, positive clockwise. Only where host.has(Host.ROTARY). */
    void turn(int steps);
}
