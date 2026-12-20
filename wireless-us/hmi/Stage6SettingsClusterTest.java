package local.pcm4;

import java.io.File;
import java.lang.reflect.*;
import java.util.HashMap;
import de.audi.atip.storage.IStorageAccess;

/** Host test of the 0.4.3 cluster profile key in Stage6Settings (fake OEM store). */
public final class Stage6SettingsClusterTest {
    static void check(boolean ok, String what) { if (!ok) throw new AssertionError(what); }
    static final HashMap<Integer, Integer> keys = new HashMap<Integer, Integer>();
    static int flushes;
    static IStorageAccess store() {
        return (IStorageAccess) Proxy.newProxyInstance(IStorageAccess.class.getClassLoader(), new Class<?>[] { IStorageAccess.class },
            new InvocationHandler() { public Object invoke(Object p, Method m, Object[] a) {
                if (m.getName().equals("getInt")) { check((Integer) a[0] == Stage6Settings.NS, "namespace");
                    Integer v = keys.get((Integer) a[1]); return v == null ? a[2] : v; }
                if (m.getName().equals("setInt")) { check((Integer) a[0] == Stage6Settings.NS, "namespace"); keys.put((Integer) a[1], (Integer) a[2]); return null; }
                throw new UnsupportedOperationException(m.getName()); } });
    }
    static String file() throws Exception {
        try { return Stage6Settings.read(Stage6Settings.CLUSTER_FILE, 96); } catch (java.io.IOException absent) { return null; }
    }
    static int ui() throws Exception {
        Field f = Stage6Settings.class.getDeclaredField("uiCluster"); f.setAccessible(true); return f.getInt(null);
    }
    public static void main(String[] args) throws Exception {
        File dir = File.createTempFile("pcm4-cluster-", ""); check(dir.delete() && dir.mkdir(), "dir");
        Stage6Settings.CLUSTER_FILE = new File(dir, "pcm4-cluster-profile").getPath();
        String base = dir.getPath() + "/", prefix = dir.getPath() + "/db-";
        Stage6Settings.Flusher flush = new Stage6Settings.Flusher() { public void flush() { flushes++; } };
        try {
            check(Stage6Settings.currentCluster() == -1, "unknown before boot");
            /* Missing key: standard published, nothing written to the store. */
            Stage6Settings.Engine e = new Stage6Settings.Engine(store(), flush, base, prefix, true);
            e.boot();
            check("PCM4PROFILE1\ncluster_profile=standard\nEND1\n".equals(file()) && ui() == 0 && keys.isEmpty(), "missing key: standard");
            /* Cayenne: own key, flushed, read back, published; the main profile key untouched. */
            check(e.command("setting", "cluster-profile-cayenne").equals("OK cluster-profile cayenne"), "cayenne saved");
            check(keys.get(Stage6Settings.CLUSTER_KEY) == (Stage6Settings.CLUSTER_TAG | 1) && flushes == 1 && keys.size() == 1, "cayenne key");
            check("PCM4PROFILE1\ncluster_profile=cayenne\nEND1\n".equals(file()) && ui() == 1, "cayenne published");
            /* A new boot reads it back. */
            new File(Stage6Settings.CLUSTER_FILE).delete();
            new Stage6Settings.Engine(store(), flush, base, prefix, true).boot();
            check("PCM4PROFILE1\ncluster_profile=cayenne\nEND1\n".equals(file()) && ui() == 1, "boot reads cayenne");
            check(e.command("setting", "cluster-profile-standard").equals("OK cluster-profile standard")
                && keys.get(Stage6Settings.CLUSTER_KEY) == Stage6Settings.CLUSTER_TAG
                && "PCM4PROFILE1\ncluster_profile=standard\nEND1\n".equals(file()) && ui() == 0, "standard saved");
            /* Foreign value: standard published, the key is never overwritten. */
            keys.put(Stage6Settings.CLUSTER_KEY, 12345);
            new Stage6Settings.Engine(store(), flush, base, prefix, true).boot();
            check("PCM4PROFILE1\ncluster_profile=standard\nEND1\n".equals(file()) && ui() == 0, "foreign: standard");
            boolean refused = false;
            try { e.command("setting", "cluster-profile-cayenne"); } catch (java.io.IOException expected) { refused = true; }
            check(refused && keys.get(Stage6Settings.CLUSTER_KEY) == 12345, "foreign key kept");
            keys.remove(Stage6Settings.CLUSTER_KEY);
            /* Java test mode (not full): no publishing, no saving. */
            new File(Stage6Settings.CLUSTER_FILE).delete();
            Stage6Settings.Engine test = new Stage6Settings.Engine(store(), flush, base, prefix, false);
            test.boot();
            check(file() == null, "java-test: nothing published");
            refused = false;
            try { test.command("setting", "cluster-profile-cayenne"); } catch (java.io.IOException expected) { refused = true; }
            check(refused && !keys.containsKey(Stage6Settings.CLUSTER_KEY), "java-test: not saved");
            /* The main profile format is unchanged: cluster actions are not profile actions. */
            refused = false;
            try { Stage6Settings.change(0, "cluster-profile-cayenne"); } catch (java.io.IOException expected) { refused = true; }
            check(refused && Stage6Settings.valid(256 | 64 | 16 | 4 | 1) && !Stage6Settings.valid(512), "profile format unchanged");
            check(Stage6Settings.clusterAction("cluster-profile-cayenne") && !Stage6Settings.clusterAction("cluster-profile-most"), "actions");
            check(!Stage6Settings.selectFromUi("cluster-profile-cayenne"), "no worker: refused");
        } finally {
            File[] f = dir.listFiles(); for (int i = 0; f != null && i < f.length; i++) f[i].delete(); dir.delete();
        }
        System.out.println("Stage6SettingsClusterTest: ok (missing/foreign key -> standard, cayenne/standard save+flush+readback+publish, "
            + "boot readback, java-test mode inert, main profile format unchanged)");
    }
}
