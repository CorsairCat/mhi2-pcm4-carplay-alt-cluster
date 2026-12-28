/*
 * PCM4 app framework core. GPL-3.0-only.
 */
package local.pcm4;

import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.io.InputStream;
import java.util.Hashtable;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

/**
 * The class loader of one Java app. It defines classes from the app.jar bytes
 * the core read and checked against the allow list, so what runs is exactly
 * what was hashed (no second read of the file). Its parent gives the app only
 * java.* and local.pcm4.api.*: the app never links against stock or core
 * classes. This is a delegation filter, not a security boundary (DESIGN.md 6).
 *
 * framework/DESIGN.md 5 names URLClassLoader; it is in the J9 image, but it
 * would read the jar again from flash after the hash check.
 */
final class Pcm4acAppsLoader extends ClassLoader {
    static final int MAX_ENTRIES = 512, MAX_UNPACKED = 2097152;

    private final Hashtable entries = new Hashtable();
    private final ClassLoader api;

    /** Unpacks jar (at most MAX_ENTRIES files, MAX_UNPACKED bytes); throws on a bad jar. */
    Pcm4acAppsLoader(byte[] jar) throws Exception {
        super(null);
        ClassLoader own = Pcm4acAppsLoader.class.getClassLoader();
        api = own;
        ZipInputStream in = new ZipInputStream(new ByteArrayInputStream(jar));
        int total = 0;
        try {
            ZipEntry e;
            byte[] buffer = new byte[4096];
            while ((e = in.getNextEntry()) != null) {
                if (e.isDirectory()) continue;
                String name = e.getName();
                if (entries.size() >= MAX_ENTRIES) throw new IllegalArgumentException("jar: too many entries");
                if (name.length() == 0 || name.length() > 200 || name.startsWith("/") || name.indexOf("..") >= 0)
                    throw new IllegalArgumentException("jar: bad entry name");
                ByteArrayOutputStream out = new ByteArrayOutputStream();
                int n;
                while ((n = in.read(buffer)) > 0) {
                    total += n;
                    if (total > MAX_UNPACKED) throw new IllegalArgumentException("jar: too big unpacked");
                    out.write(buffer, 0, n);
                }
                entries.put(name, out.toByteArray());
            }
        } finally {
            in.close();
        }
    }

    /** java.* and the API from the core's own loader; everything else only from the app jar. */
    static boolean shared(String name) {
        return name.startsWith("java.") || name.startsWith("local.pcm4.api.");
    }

    protected synchronized Class loadClass(String name, boolean resolve) throws ClassNotFoundException {
        Class c = findLoadedClass(name);
        if (c == null) {
            if (shared(name)) c = Class.forName(name, false, api);
            else c = findClass(name);
        }
        if (resolve) resolveClass(c);
        return c;
    }

    protected Class findClass(String name) throws ClassNotFoundException {
        if (shared(name)) throw new ClassNotFoundException(name);
        byte[] b = (byte[])entries.get(name.replace('.', '/') + ".class");
        if (b == null) throw new ClassNotFoundException(name);
        return defineClass(name, b, 0, b.length);
    }

    /** The app's own resources (Class.getResourceAsStream("/x.png") and the like). */
    public InputStream getResourceAsStream(String name) {
        String n = name.startsWith("/") ? name.substring(1) : name;
        byte[] b = (byte[])entries.get(n);
        return b == null ? null : new ByteArrayInputStream(b);
    }

    /** No URL resources: only getResourceAsStream. */
    public java.net.URL getResource(String name) {
        return null;
    }

    /** Drops the unpacked bytes (after stop). */
    void drop() {
        entries.clear();
    }
}
