/*
 * PCM4 app framework core. GPL-3.0-only.
 */
package local.pcm4;

/** The HMI family this jar is built for ("cn" or "us"); build-apps.sh writes it per family. */
final class Pcm4acAppsFamily {
    private Pcm4acAppsFamily() { }

    static String name() { return "@FAMILY@"; }
}
