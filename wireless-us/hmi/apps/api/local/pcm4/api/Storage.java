/*
 * PCM4 app framework, Host API level 1. GPL-3.0-only.
 */
package local.pcm4.api;

/**
 * The app's own files, kept across restarts (written within about 10 s).
 * Names: 1..32 of a-z 0-9 . _ -; at most 16384 bytes a file, 65536 bytes and
 * 16 files per app.
 */
public interface Storage {
    int MAX_FILE = 16384, MAX_TOTAL = 65536, MAX_FILES = 16;

    /** The file's bytes, or null. */
    byte[] read(String name);

    /** false when over a limit or not queued. */
    boolean write(String name, byte[] data);

    boolean delete(String name);
}
