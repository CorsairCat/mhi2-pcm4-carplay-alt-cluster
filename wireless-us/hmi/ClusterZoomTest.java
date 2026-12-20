package local.pcm4;

import java.io.File;
import java.lang.reflect.Constructor;
import java.lang.reflect.Field;
import java.lang.reflect.InvocationHandler;
import java.lang.reflect.Method;
import java.lang.reflect.Proxy;

/**
 * A21 r3 cluster map zoom, run against the patched add-on and the region's
 * stock.jar (build-region-hmi.sh):
 *   java -cp tests:OUT.jar:stock.jar local.pcm4.ClusterZoomTest
 *
 * Runs the patched stock CombiBAPListener.setMapScale(int) on an instance with
 * a recording CombiBAPServiceNavi: the MapScale_Status reply (updateMapScale)
 * must follow every request, consumed or not. Checks the gate (switch, cluster
 * owner, zero steps, write failure), the step record and the bounded log, and
 * the injected ProjectionBridge.pcm4ClusterOwned().
 */
public final class ClusterZoomTest {
    static final String COMBI = "de.audi.tghu.navi.app.cluster.CombiBAPListener";
    static int replies, lastScale;

    static void check(boolean ok, String what) {
        if (!ok) throw new AssertionError(what);
    }

    static Object unsafe() throws Exception {
        Class c = Class.forName("sun.misc.Unsafe");
        Field f = c.getDeclaredField("theUnsafe");
        f.setAccessible(true);
        return f.get(null);
    }

    static Object allocate(String name) throws Exception {
        Object u = unsafe();
        Method m = u.getClass().getMethod("allocateInstance", new Class[] { Class.class });
        return m.invoke(u, new Object[] { Class.forName(name) });
    }

    static Object unsafeAllocate(Class c) throws Exception {
        Object u = unsafe();
        Method m = u.getClass().getMethod("allocateInstance", new Class[] { Class.class });
        return m.invoke(u, new Object[] { c });
    }

    /* MapManager is abstract and its Porsche subclass pulls in diagnosis classes:
     * an empty concrete subclass (ASM, test classpath) is enough for getMapKombi(). */
    static Class mapManagerClass() throws Exception {
        org.objectweb.asm.ClassWriter w = new org.objectweb.asm.ClassWriter(0);
        w.visit(org.objectweb.asm.Opcodes.V1_4, org.objectweb.asm.Opcodes.ACC_PUBLIC, "pcm4test/Maps", null,
            "de/audi/tghu/navi/app/map/MapManager", null);
        w.visitEnd();
        final byte[] data = w.toByteArray();
        ClassLoader loader = new ClassLoader(ClusterZoomTest.class.getClassLoader()) {
            protected Class findClass(String name) throws ClassNotFoundException {
                if (!name.equals("pcm4test.Maps")) throw new ClassNotFoundException(name);
                return defineClass(name, data, 0, data.length);
            }
        };
        return loader.loadClass("pcm4test.Maps");
    }

    static Field field(Class c, String name) throws Exception {
        for (; c != null; c = c.getSuperclass()) {
            try {
                Field f = c.getDeclaredField(name);
                f.setAccessible(true);
                return f;
            } catch (NoSuchFieldException next) { }
        }
        throw new NoSuchFieldException(name);
    }

    static Object listener() throws Exception {
        Object l = allocate(COMBI);
        Class service = Class.forName("de.audi.atip.interapp.combi.bap.navi.CombiBAPServiceNavi");
        Object proxy = Proxy.newProxyInstance(service.getClassLoader(), new Class[] { service }, new InvocationHandler() {
            public Object invoke(Object p, Method m, Object[] a) {
                if (m.getName().equals("updateMapScale")) {
                    replies++;
                    lastScale = ((Integer) a[2]).intValue();
                }
                Class r = m.getReturnType();
                if (r == Boolean.TYPE) return Boolean.FALSE;
                if (r == Integer.TYPE) return new Integer(0);
                if (r == Long.TYPE) return new Long(0);
                return null;
            }
        });
        field(l.getClass(), "combiservice").set(l, proxy);
        Object distance = allocate("de.audi.tghu.navi.app.cluster.BAPDistanceFormatter$BAPDistance");
        field(l.getClass(), "mapScale").set(l, distance);
        field(l.getClass(), "logChannel").set(l, Class.forName("de.audi.atip.log.NullLogChannel")
            .getMethod("getInstance", new Class[0]).invoke(null, new Object[0]));
        /* No cluster map: the stock body skips the context increment and goes to its reply. */
        Object maps = unsafeAllocate(mapManagerClass());
        field(maps.getClass(), "maps").set(maps,
            java.lang.reflect.Array.newInstance(Class.forName("de.audi.tghu.navi.app.map.AbstractMap"), 8));
        field(l.getClass(), "mapManager").set(l, maps);
        return l;
    }

    static void setMapScale(Object l, int steps) throws Exception {
        l.getClass().getMethod("setMapScale", new Class[] { Integer.TYPE }).invoke(l, new Object[] { new Integer(steps) });
    }

    static void put(String path, String text) throws Exception {
        java.io.FileOutputStream out = new java.io.FileOutputStream(path);
        try { out.write(text.getBytes("US-ASCII")); } finally { out.close(); }
    }

    static String read(File f) {
        String s = ClusterZoom.read(f.getPath(), 65536);
        return s == null ? "" : s;
    }

    static String lastLine(File f) {
        String s = read(f).trim();
        return s.substring(s.lastIndexOf('\n') + 1);
    }

    public static void main(String[] args) throws Throwable {
        File dir = File.createTempFile("pcm4-zoom-", "");
        check(dir.delete() && dir.mkdir(), "temp dir");
        File state = new File(dir, "flags"), request = new File(dir, "zoom"), log = new File(dir, "zoom.log");
        ClusterZoom.statePath = state.getPath();
        ClusterZoom.requestPath = request.getPath();
        ClusterZoom.logPath = log.getPath();
        try {
            /* Mapping: signed steps, clamped to 8 per request. */
            check(ClusterZoom.clamp(3) == 3 && ClusterZoom.clamp(-2) == -2 && ClusterZoom.clamp(40) == 8
                && ClusterZoom.clamp(-40) == -8 && ClusterZoom.clamp(0) == 0, "clamp");
            /* Switch: default on; key zoom of the keeper's state. */
            check(ClusterZoom.enabled(), "absent state = on");
            put(state.getPath(), "vehicle=1\neap=0\nmotion=1\nzoom=0\n");
            check(!ClusterZoom.enabled(), "zoom=0");
            put(state.getPath(), "zoom=1\n");
            check(ClusterZoom.enabled(), "zoom=1");
            put(state.getPath(), "zoom=2\n");
            check(ClusterZoom.enabled(), "invalid = on");
            state.delete();

            Object l = listener();
            /* Owner + switch on: consumed, record written, stock reply sent with the unchanged scale. */
            ClusterZoom.testOwned = 1;
            setMapScale(l, 2);
            check(replies == 1 && lastScale == 0, "reply after consumed step");
            String e = "" + ClusterZoom.EPOCH;
            check(read(request).equals("PCM4ZOOM1\n" + e + " 1 2 2\nEND1\n"), "record 1: " + read(request));
            check(lastLine(log).indexOf(" steps=2 step=2 autozoom=0 autozoom_active=0 scale_old=0 scale_new=0 switch=1 cluster=1 consumed=1 result=sent seq=1") > 0,
                lastLine(log));
            setMapScale(l, -40);
            check(replies == 2 && read(request).equals("PCM4ZOOM1\n" + e + " 2 -6 -8\nEND1\n"), "clamped record " + read(request));
            /* Not on the cluster: stock path, reply still sent, no record. */
            ClusterZoom.testOwned = 0;
            setMapScale(l, 1);
            check(replies == 3 && read(request).indexOf(" 2 -6 -8\n") > 0, "not on cluster");
            check(lastLine(log).indexOf("consumed=0 result=not-on-cluster") > 0, lastLine(log));
            /* Switch off: stock. */
            ClusterZoom.testOwned = 1;
            put(state.getPath(), "zoom=0\n");
            setMapScale(l, 1);
            check(replies == 4 && read(request).indexOf(" 2 -6 -8\n") > 0, "switch off");
            check(lastLine(log).indexOf("switch=0 cluster=0 consumed=0 result=switch-off") > 0, lastLine(log));
            state.delete();
            /* Zero steps (auto-zoom setting changes arrive with 0): stock. */
            setMapScale(l, 0);
            check(replies == 5 && lastLine(log).indexOf("result=no-step") > 0, "zero steps");
            /* Auto-zoom state is logged as the listener holds it. */
            field(l.getClass(), "autoZoomSetting").setInt(l, 1);
            field(l.getClass(), "autoZoomActive").setBoolean(l, true);
            setMapScale(l, 1);
            check(replies == 6 && lastLine(log).indexOf("autozoom=1 autozoom_active=1") > 0, lastLine(log));
            check(read(request).equals("PCM4ZOOM1\n" + e + " 3 -5 1\nEND1\n"), "record 3 " + read(request));
            /* Write failure: not consumed (stock), sequence unchanged. */
            ClusterZoom.requestPath = new File(dir, "missing/zoom").getPath();
            setMapScale(l, 1);
            check(replies == 7 && lastLine(log).indexOf("consumed=0 result=write-failed seq=3") > 0, lastLine(log));
            ClusterZoom.requestPath = request.getPath();
            setMapScale(l, 1);
            check(read(request).equals("PCM4ZOOM1\n" + e + " 4 -4 1\nEND1\n"), "after failure " + read(request));
            /* No scale yet: -1 logged, reply path unchanged (stock sends nothing without a scale). */
            field(l.getClass(), "mapScale").set(l, null);
            setMapScale(l, 1);
            check(replies == 8 && lastLine(log).indexOf("scale_old=-1") > 0, "no scale " + replies + " " + lastLine(log));

            /* The log stays bounded and holds numbers only. */
            ClusterZoom.testOwned = 0;
            for (int i = 0; i < 400; i++) ClusterZoom.scale(1, 0, false, 12345);
            check(log.length() <= ClusterZoom.LOG_MAX + 512, "log bounded " + log.length());
            String text = read(log);
            for (int i = 0; i < text.length(); i++) {
                char c = text.charAt(i);
                check(c == '\n' || (c >= ' ' && c < 127), "printable log");
            }

            /* The injected accessor: CarPlay owns the cluster only with a configured
             * context, a fresh marker, no collision and a navigation page (72..77). */
            ClusterZoom.testOwned = -1;
            check(!ProjectionBridge.pcm4ClusterOwned(), "no marker yet");
            Class bridge = ProjectionBridge.class;
            Field context = field(bridge, "CONTEXT"), ready = field(bridge, "ready"),
                stopped = field(bridge, "stopped"), latest = field(bridge, "latest");
            check(context.getInt(null) == 900, "context property");
            Class requestClass = Class.forName("local.pcm4.ProjectionBridge$Request");
            Constructor make = requestClass.getDeclaredConstructors()[0];
            make.setAccessible(true);
            check(!ProjectionBridge.pcm4ClusterOwned(), "no request");
            ready.setBoolean(null, true);
            latest.set(null, make.newInstance(new Object[] { null, new Integer(1), new Integer(72), null }));
            check(ProjectionBridge.pcm4ClusterOwned(), "map page owned");
            latest.set(null, make.newInstance(new Object[] { null, new Integer(1), new Integer(77), null }));
            check(ProjectionBridge.pcm4ClusterOwned(), "77 owned");
            latest.set(null, make.newInstance(new Object[] { null, new Integer(1), new Integer(78), null }));
            check(!ProjectionBridge.pcm4ClusterOwned(), "other page");
            latest.set(null, make.newInstance(new Object[] { null, new Integer(1), new Integer(72), null }));
            ready.setBoolean(null, false);
            check(!ProjectionBridge.pcm4ClusterOwned(), "marker stale");
            ready.setBoolean(null, true);
            stopped.setBoolean(null, true);
            check(!ProjectionBridge.pcm4ClusterOwned(), "collision stop");
            stopped.setBoolean(null, false);
            /* Through the hook: owned page consumes, others reach stock. */
            field(l.getClass(), "mapScale").set(l, allocate("de.audi.tghu.navi.app.cluster.BAPDistanceFormatter$BAPDistance"));
            int before = replies;
            setMapScale(l, -1);
            check(replies == before + 1 && lastLine(log).indexOf("cluster=1 consumed=1 result=sent") > 0, lastLine(log));
            latest.set(null, make.newInstance(new Object[] { null, new Integer(1), new Integer(10), null }));
            setMapScale(l, -1);
            check(replies == before + 2 && lastLine(log).indexOf("cluster=0 consumed=0 result=not-on-cluster") > 0, lastLine(log));
        } finally {
            File[] files = dir.listFiles();
            for (int i = 0; files != null && i < files.length; i++) files[i].delete();
            dir.delete();
        }
        System.out.println("ClusterZoomTest: ok (patched stock setMapScale: MapScale_Status reply after every request; "
            + "step record and clamp; cluster owner, switch, zero-step and write-failure gates; bounded numeric log; "
            + "ProjectionBridge.pcm4ClusterOwned)");
    }
}
