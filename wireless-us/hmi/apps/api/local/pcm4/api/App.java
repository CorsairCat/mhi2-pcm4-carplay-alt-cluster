/*
 * PCM4 app framework, Host API level 1. GPL-3.0-only.
 */
package local.pcm4.api;

/**
 * An app. The class named by entry= in app.properties implements this and has
 * a public no-argument constructor.
 *
 * Every call comes on the app's own thread (never the HMI thread), one at a
 * time, with a time limit (start 5 s, the others 2 s). A call that throws or
 * runs over its limit stops the app and counts as a failure; two failures in
 * a row switch the app off until it is switched on again in the Apps list.
 *
 * Order: start, then onShow / onHide for each time the app is opened and
 * closed, then stop (when the CarPlay settings page closes, the screen is
 * left, memory runs low, or after a failure). Nothing runs at boot.
 */
public interface App {
    /** Once, after loading. Keep the host; do not draw yet. */
    void start(Host host) throws Exception;

    /** The app's page is shown. Build or update its items on the surface. */
    void onShow(Surface surface) throws Exception;

    /** The page is hidden. The surface stops taking calls after this returns. */
    void onHide() throws Exception;

    /** The app is unloaded. End every thread the app started. */
    void stop() throws Exception;
}
