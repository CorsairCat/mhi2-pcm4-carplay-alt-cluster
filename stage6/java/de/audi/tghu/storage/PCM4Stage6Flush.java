package de.audi.tghu.storage;

/** Accesses the stock package-private interface without changing its visibility. */
public final class PCM4Stage6Flush {
    private PCM4Stage6Flush() { }
    public static void flush(Object provider) {
        ((StorageProvider)provider).flush();
    }
}
