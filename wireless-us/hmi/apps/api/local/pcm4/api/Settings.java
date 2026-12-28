/*
 * PCM4 app framework, Host API level 1. GPL-3.0-only.
 */
package local.pcm4.api;

/**
 * The app's settings, declared in app.properties (setting.KEY.values=a,b,c,
 * setting.KEY.default=a, setting.KEY.name=Text) and shown by the core as rows
 * of the app's entry in the Apps list. Changing a row needs no app code.
 */
public interface Settings {
    /** The current value of a declared key (its default until changed); null for an undeclared key. */
    String get(String key);

    /** Calls listener.changed(key) on the app's thread after a row changed; null stops it. */
    void listen(Listener listener);

    interface Listener {
        void changed(String key);
    }
}
