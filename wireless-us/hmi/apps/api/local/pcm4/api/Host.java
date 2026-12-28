/*
 * PCM4 app framework, Host API level 1. GPL-3.0-only.
 */
package local.pcm4.api;

/**
 * What the PCM offers an app. A part the core cannot give on this unit throws
 * UnsupportedOperationException; ask has() first.
 */
public interface Host {
    /** The Host API level of this core (1). */
    int LEVEL = 1;

    /** Parts for has(). */
    String VEHICLE = "vehicle", LOG = "log", STORAGE = "storage", SETTINGS = "settings", SURFACE = "surface",
           TOUCH = "input.touch", ROTARY = "input.rotary", UNITS = "units";

    /** Unit kinds for units(); values METRIC or IMPERIAL. */
    int UNIT_SPEED = 0, UNIT_DISTANCE = 1, UNIT_TEMPERATURE = 2;
    int METRIC = 1, IMPERIAL = 2;

    int level();

    boolean has(String part);

    /** The app id from app.properties. */
    String appId();

    /** The PCM display language: "en", "de", "fr", "it", "es", "zh_CN", "zh_TW", "ja", "ru" or another code. */
    String language();

    /** The PCM unit setting of a kind (UNIT_*): METRIC or IMPERIAL. */
    int units(int kind);

    /** Read-only car values (needs=vehicle in app.properties). */
    Vehicle vehicle();

    Log log();

    /** The app's own small files (needs=storage). */
    Storage storage();

    /** The values of the setting.* rows of app.properties. */
    Settings settings();
}
