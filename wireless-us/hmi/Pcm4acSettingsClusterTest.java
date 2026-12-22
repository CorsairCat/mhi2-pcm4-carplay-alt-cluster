package local.pcm4;

import java.io.File;
import java.lang.reflect.*;
import java.util.HashMap;
import de.audi.atip.storage.IStorageAccess;

/** Host test of the 0.4.3 cluster profile key in Pcm4acSettings (fake OEM store). */
public final class Pcm4acSettingsClusterTest {
    static void check(boolean ok, String what) { if (!ok) throw new AssertionError(what); }
    static final HashMap<Integer, Integer> keys = new HashMap<Integer, Integer>();
    static int flushes;
    static IStorageAccess store() {
        return (IStorageAccess) Proxy.newProxyInstance(IStorageAccess.class.getClassLoader(), new Class<?>[] { IStorageAccess.class },
            new InvocationHandler() { public Object invoke(Object p, Method m, Object[] a) {
                if (m.getName().equals("getInt")) { check((Integer) a[0] == Pcm4acSettings.NS, "namespace");
                    Integer v = keys.get((Integer) a[1]); return v == null ? a[2] : v; }
                if (m.getName().equals("setInt")) { check((Integer) a[0] == Pcm4acSettings.NS, "namespace"); keys.put((Integer) a[1], (Integer) a[2]); return null; }
                throw new UnsupportedOperationException(m.getName()); } });
    }
    static String file() throws Exception {
        try { return Pcm4acSettings.read(Pcm4acSettings.CLUSTER_FILE, 96); } catch (java.io.IOException absent) { return null; }
    }
    static int ui() throws Exception {
        Field f = Pcm4acSettings.class.getDeclaredField("uiCluster"); f.setAccessible(true); return f.getInt(null);
    }
    public static void main(String[] args) throws Exception {
        File dir = File.createTempFile("pcm4-cluster-", ""); check(dir.delete() && dir.mkdir(), "dir");
        Pcm4acSettings.CLUSTER_FILE = new File(dir, "pcm4-cluster-profile").getPath();
        String base = dir.getPath() + "/", prefix = dir.getPath() + "/db-";
        Pcm4acSettings.Flusher flush = new Pcm4acSettings.Flusher() { public void flush() { flushes++; } };
        try {
            check(Pcm4acSettings.currentCluster() == -1, "unknown before boot");
            /* Missing key: standard published, nothing written to the store. */
            Pcm4acSettings.Engine e = new Pcm4acSettings.Engine(store(), flush, base, prefix, true);
            e.boot();
            check("PCM4PROFILE1\ncluster_profile=standard\nEND1\n".equals(file()) && ui() == 0 && keys.isEmpty(), "missing key: standard");
            /* Cayenne: own key, flushed, read back, published; the main profile key untouched. */
            check(e.command("setting", "cluster-profile-cayenne").equals("OK cluster-profile cayenne"), "cayenne saved");
            check(keys.get(Pcm4acSettings.CLUSTER_KEY) == (Pcm4acSettings.CLUSTER_TAG | 1) && flushes == 1 && keys.size() == 1, "cayenne key");
            check("PCM4PROFILE1\ncluster_profile=cayenne\nEND1\n".equals(file()) && ui() == 1, "cayenne published");
            /* A new boot reads it back. */
            new File(Pcm4acSettings.CLUSTER_FILE).delete();
            new Pcm4acSettings.Engine(store(), flush, base, prefix, true).boot();
            check("PCM4PROFILE1\ncluster_profile=cayenne\nEND1\n".equals(file()) && ui() == 1, "boot reads cayenne");
            check(e.command("setting", "cluster-profile-standard").equals("OK cluster-profile standard")
                && keys.get(Pcm4acSettings.CLUSTER_KEY) == Pcm4acSettings.CLUSTER_TAG
                && "PCM4PROFILE1\ncluster_profile=standard\nEND1\n".equals(file()) && ui() == 0, "standard saved");
            /* Foreign value: standard published, the key is never overwritten. */
            keys.put(Pcm4acSettings.CLUSTER_KEY, 12345);
            new Pcm4acSettings.Engine(store(), flush, base, prefix, true).boot();
            check("PCM4PROFILE1\ncluster_profile=standard\nEND1\n".equals(file()) && ui() == 0, "foreign: standard");
            boolean refused = false;
            try { e.command("setting", "cluster-profile-cayenne"); } catch (java.io.IOException expected) { refused = true; }
            check(refused && keys.get(Pcm4acSettings.CLUSTER_KEY) == 12345, "foreign key kept");
            keys.remove(Pcm4acSettings.CLUSTER_KEY);
            /* Java test mode (not full): no publishing, no saving. */
            new File(Pcm4acSettings.CLUSTER_FILE).delete();
            Pcm4acSettings.Engine test = new Pcm4acSettings.Engine(store(), flush, base, prefix, false);
            test.boot();
            check(file() == null, "java-test: nothing published");
            refused = false;
            try { test.command("setting", "cluster-profile-cayenne"); } catch (java.io.IOException expected) { refused = true; }
            check(refused && !keys.containsKey(Pcm4acSettings.CLUSTER_KEY), "java-test: not saved");
            /* The main profile format is unchanged: cluster actions are not profile actions. */
            refused = false;
            try { Pcm4acSettings.change(0, "cluster-profile-cayenne"); } catch (java.io.IOException expected) { refused = true; }
            check(refused && Pcm4acSettings.valid(256 | 64 | 16 | 4 | 1) && !Pcm4acSettings.valid(512), "profile format unchanged");
            check(Pcm4acSettings.clusterAction("cluster-profile-cayenne") && !Pcm4acSettings.clusterAction("cluster-profile-most"), "actions");
            check(!Pcm4acSettings.selectFromUi("cluster-profile-cayenne"), "no worker: refused");
        } finally {
            File[] f = dir.listFiles(); for (int i = 0; f != null && i < f.length; i++) f[i].delete(); dir.delete();
        }
        System.out.println("Pcm4acSettingsClusterTest: ok (missing/foreign key -> standard, cayenne/standard save+flush+readback+publish, "
            + "boot readback, java-test mode inert, main profile format unchanged)");
    }
}
