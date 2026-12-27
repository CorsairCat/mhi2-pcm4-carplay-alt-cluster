package de.audi.tghu.storage;

/** Accesses the stock package-private interface without changing its visibility. */
public final class Pcm4acFlush {
    private Pcm4acFlush() { }
    public static void flush(Object provider) {
        ((StorageProvider)provider).flush();
    }
}
