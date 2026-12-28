/*
 * PCM4 app framework, Host API level 1. GPL-3.0-only.
 */
package local.pcm4.api;

/**
 * One line to /tmp/pcm4ac-apps.log, never blocking. Numbers, states and
 * lengths only: no names, addresses, VINs, serials or phone data. At most 160
 * characters a line and 20 lines in 10 s per app; more is dropped.
 */
public interface Log {
    int INFO = 1, WARN = 2, ERROR = 3;

    void log(int level, String text);
}
