package local.pcm4;

import org.dsi.ifc.bluetooth.TrustedDevice;
import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.lang.reflect.InvocationHandler;
import java.lang.reflect.Method;
import java.lang.reflect.Proxy;
import java.util.ArrayList;
import java.util.List;
import java.util.jar.JarEntry;
import java.util.jar.JarFile;
import org.dsi.ifc.bluetooth.DSIBluetooth;
import org.objectweb.asm.ClassReader;
import org.objectweb.asm.tree.AbstractInsnNode;
import org.objectweb.asm.tree.ClassNode;
import org.objectweb.asm.tree.MethodInsnNode;
import org.objectweb.asm.tree.MethodNode;

/**
 * Host check (0.6.16): the pairing window (Pcm4acPairWindow) against a recording
 * DSIBluetooth, and the three hooks in a built add-on jar.
 *
 * It creates the on-car switch files (/mnt/app/root/pcm4-wireless/pcm4ac-hmi-callback,
 * /ramdisk/var/run/pcm4-wireless/active), so it runs only inside the build
 * container (build-region-hmi.sh, /.dockerenv).
 */
public final class Pcm4acPairWindowTest {
    static final String SDS = "de/audi/app/sdsmanager/SDSHMIListener";
    static final String BTDSI = "de/audi/app/terminalmode/bt/dsi/BTDSIController";
    static final String PAIR = "local/pcm4/Pcm4acPairWindow";

    static void require(boolean ok, String message) {
        if (!ok) throw new AssertionError(message);
    }

    /** setAccessibleMode values the fake service received. */
    static final List<Integer> calls = new ArrayList<Integer>();
    static boolean failSet;

    static DSIBluetooth fake() {
        return (DSIBluetooth) Proxy.newProxyInstance(Pcm4acPairWindowTest.class.getClassLoader(),
            new Class[] { DSIBluetooth.class }, new InvocationHandler() {
                public Object invoke(Object self, Method m, Object[] a) {
                    if (m.getName().equals("setAccessibleMode")) {
                        if (failSet) throw new IllegalStateException("fake DSI failure");
                        synchronized (calls) { calls.add((Integer) a[0]); }
                        return null;
                    }
                    if (m.getName().equals("hashCode")) return Integer.valueOf(System.identityHashCode(self));
                    if (m.getName().equals("equals")) return Boolean.valueOf(self == a[0]);
                    if (m.getName().equals("toString")) return "fake DSIBluetooth";
                    Class r = m.getReturnType();
                    if (r == boolean.class) return Boolean.FALSE;
                    if (r == int.class) return Integer.valueOf(0);
                    if (r == long.class) return Long.valueOf(0L);
                    return null;
                }
            });
    }

    static Object handler(final boolean active) throws Exception {
        Class<?> c = Class.forName("de.audi.app.sdsmanager.apps.terminalmode.ITerminalModeSDSHandler");
        return Proxy.newProxyInstance(Pcm4acPairWindowTest.class.getClassLoader(), new Class[] { c }, new InvocationHandler() {
            public Object invoke(Object self, Method m, Object[] a) {
                if (m.getName().equals("isTerminalModeDeviceActive")) return Boolean.valueOf(active);
                Class r = m.getReturnType();
                if (r == boolean.class) return Boolean.FALSE;
                if (r == int.class) return Integer.valueOf(0);
                return null;
            }
        });
    }

    static List<Integer> took() {
        synchronized (calls) {
            List<Integer> out = new ArrayList<Integer>(calls);
            calls.clear();
            return out;
        }
    }

    static String read(File f) throws Exception {
        if (!f.isFile()) return "";
        InputStream in = new java.io.FileInputStream(f);
        try {
            java.io.ByteArrayOutputStream out = new java.io.ByteArrayOutputStream();
            byte[] b = new byte[4096];
            for (int n; (n = in.read(b)) > 0;) out.write(b, 0, n);
            return out.toString("US-ASCII");
        } finally {
            in.close();
        }
    }

    static TrustedDevice phone(String address, int profiles) {
        TrustedDevice phone = new TrustedDevice();
        phone.deviceAddress = address;
        phone.activeServiceTypes = profiles;
        return phone;
    }

    static void touch(File f) throws Exception {
        f.getParentFile().mkdirs();
        new FileOutputStream(f).close();
    }

    static void write(File f, String s) throws Exception {
        f.getParentFile().mkdirs();
        FileOutputStream out = new FileOutputStream(f);
        try { out.write(s.getBytes("US-ASCII")); } finally { out.close(); }
    }

    static int phase() {
        return Pcm4acPairWindow.view()[0];
    }

    public static void main(String[] args) throws Exception {
        require(new File("/.dockerenv").exists(), "Pcm4acPairWindowTest writes /mnt and /ramdisk: run it in the build container");
        File enabled = new File("/mnt/app/root/pcm4-wireless/pcm4ac-hmi-callback");
        File active = new File("/ramdisk/var/run/pcm4-wireless/active");
        File resetting = new File("/mnt/persist/pcm4-wireless/resetting");
        File window = new File("/tmp/carplay_pair_window");
        File log = new File("/tmp/pcm4-pair-window.log");
        log.delete();
        resetting.delete();
        active.delete();   // an earlier run may leave it
        touch(enabled);
        // An HMI restart left a window open with restore=3: the class load removes the file
        // and the first DSIBluetooth puts mode 3 back.
        write(window, "reason=stalk opened=1 until=2 seq=1 restore=3\n");
        require(Pcm4acPairWindow.ENABLED.getPath().equals(enabled.getPath())
            && Pcm4acPairWindow.ACTIVE.getPath().equals(active.getPath())
            && Pcm4acPairWindow.WINDOW.getPath().equals(window.getPath()), "paths");
        require(Pcm4acPairWindow.staleRestore == 3 && !window.exists(), "stale window read at class load " + Pcm4acPairWindow.staleRestore);
        require(Pcm4acPairWindow.WINDOW_MS == 180000L, "3 minutes");

        // Wireless not running: unavailable, a press opens nothing.
        require(phase() == Pcm4acPairWindow.UNAVAILABLE, "no active marker: unavailable");
        Pcm4acPairWindow.sdsKey(null, Pcm4acPairWindow.PTT_LONG);
        require(phase() == Pcm4acPairWindow.UNAVAILABLE && took().isEmpty(), "nothing opens without wireless");
        touch(active);
        // 0.7.0: an install whose wireless build is still older (cn-* names) keeps the window.
        File legacy = new File("/mnt/app/root/pcm4-wireless/cn-hmi-callback");
        // (looked at after the "unavailable" result of the press above has faded)
        long later = System.currentTimeMillis() + Pcm4acPairWindow.RESULT_MS + 1000L;
        require(Pcm4acPairWindow.INSTANCE.view(later)[0] == Pcm4acPairWindow.IDLE, "switch file: idle");
        enabled.delete();
        require(Pcm4acPairWindow.INSTANCE.view(later)[0] == Pcm4acPairWindow.UNAVAILABLE, "no switch file: unavailable");
        touch(legacy);
        require(Pcm4acPairWindow.INSTANCE.view(later)[0] == Pcm4acPairWindow.IDLE, "older install switch name accepted");
        legacy.delete();
        touch(enabled);

        // Before Bluetooth is known the window cannot open (FAILED shown).
        Pcm4acPairWindow.INSTANCE.open("menu", 10000L);
        require(Pcm4acPairWindow.INSTANCE.view(10001L)[0] == Pcm4acPairWindow.FAILED && took().isEmpty(), "no Bluetooth: failed");

        DSIBluetooth bt = fake();
        Pcm4acPairWindow.bluetooth(bt);
        require(took().equals(java.util.Arrays.asList(new Integer[] { Integer.valueOf(3) })) && Pcm4acPairWindow.staleRestore == -1,
            "stale restore put back once");
        Pcm4acPairWindow.bluetooth(bt);
        require(took().isEmpty(), "stale restore only once");

        final int[] refreshes = { 0 };
        Pcm4acPairWindow.listen(new Runnable() { public void run() { refreshes[0]++; } });

        // Mode 3 (stock invisible). A short press, and a long press with a CarPlay device active, open nothing.
        Pcm4acPairWindow.accessibleMode(3, false, 1);
        Pcm4acPairWindow.sdsKey(null, Pcm4acPairWindow.PTT);
        Pcm4acPairWindow.sdsKey(handler(true), Pcm4acPairWindow.PTT_LONG);
        require(phase() == Pcm4acPairWindow.IDLE && took().isEmpty(), "short press / active device: no window");
        require(read(log).indexOf("CarPlay device active, Siri gets it") >= 0, "active device logged");

        // Long press with no device: visible, window file, countdown, page refreshed.
        long t0 = System.currentTimeMillis();
        Pcm4acPairWindow.sdsKey(handler(false), Pcm4acPairWindow.PTT_LONG);
        require(took().equals(java.util.Arrays.asList(new Integer[] { Integer.valueOf(4) })), "set visible (4)");
        int[] v = Pcm4acPairWindow.view();
        require(v[0] == Pcm4acPairWindow.OPEN && v[1] >= 178 && v[1] <= 180, "open with countdown " + v[1]);
        require(read(window).indexOf("reason=stalk") >= 0 && read(window).indexOf("restore=3") >= 0, "window file " + read(window));
        require(refreshes[0] > 0, "page told");
        Pcm4acPairWindow.accessibleMode(4, false, 1);
        // The same press again (debounce) changes nothing; the page row then stops it.
        Pcm4acPairWindow.sdsKey(handler(false), Pcm4acPairWindow.PTT_LONG);
        require(took().isEmpty() && phase() == Pcm4acPairWindow.OPEN, "debounced");
        Pcm4acPairWindow.toggle();
        require(took().equals(java.util.Arrays.asList(new Integer[] { Integer.valueOf(3) })) && !window.exists(), "stop restores 3");
        require(phase() == Pcm4acPairWindow.STOPPED, "stopped shown");
        Pcm4acPairWindow.accessibleMode(3, false, 1);

        // Page row opens; a new bond inside the window ends it (PAIRED) and returns true.
        long t1 = t0 + 10000L;
        Pcm4acPairWindow.INSTANCE.open("menu", t1);
        require(took().equals(java.util.Arrays.asList(new Integer[] { Integer.valueOf(4) })), "menu opens");
        Pcm4acPairWindow.accessibleMode(4, false, 1);
        require(Pcm4acPairWindow.bonded(t1 + 5000L), "bond inside window tags pair");
        require(took().equals(java.util.Arrays.asList(new Integer[] { Integer.valueOf(3) })), "paired restores 3");
        require(Pcm4acPairWindow.INSTANCE.view(t1 + 6000L)[0] == Pcm4acPairWindow.PAIRED, "paired shown");
        require(Pcm4acPairWindow.INSTANCE.view(t1 + 5000L + Pcm4acPairWindow.RESULT_MS + 1L)[0] == Pcm4acPairWindow.IDLE, "result fades");
        Pcm4acPairWindow.accessibleMode(3, false, 1);
        require(Pcm4acPairWindow.bonded(t1 + 7000L), "0.6.17: first bond outside the window, PCM invisible: still tagged pair");
        // Pairing from the PCM Bluetooth menu (stock visible, no window): tagged, nothing closed or set.
        Pcm4acPairWindow.accessibleMode(4, false, 1);
        require(Pcm4acPairWindow.bonded(t1 + 8000L) && took().isEmpty() && !window.exists(), "bond while the PCM is visible: pair tag");
        Pcm4acPairWindow.accessibleMode(6, false, 1);
        require(Pcm4acPairWindow.bonded(t1 + 8500L), "limited discoverable counts");
        Pcm4acPairWindow.accessibleMode(3, false, 1);
        require(read(log).indexOf("new bond while the PCM is visible (mode 4): first pairing, one CarPlay call") >= 0, "visible bond logged");
        require(read(log).indexOf(": first pairing, one CarPlay call") >= 0 && read(log).indexOf("new bond outside the pairing window") >= 0, "invisible bond logged");

        // Visibility changed in the PCM during the window: left as the user set it.
        long t2 = t1 + 20000L;
        Pcm4acPairWindow.INSTANCE.open("menu", t2);
        took();
        Pcm4acPairWindow.accessibleMode(6, false, 1);
        Pcm4acPairWindow.INSTANCE.close(Pcm4acPairWindow.STOPPED, "test", t2 + 1000L);
        require(took().isEmpty() && read(log).indexOf("accessible mode 6 kept (changed in the PCM)") >= 0, "user change kept");

        // Already visible (stock "visible" setting): not touched, not put back.
        Pcm4acPairWindow.accessibleMode(4, false, 1);
        long t3 = t2 + 20000L;
        Pcm4acPairWindow.INSTANCE.open("menu", t3);
        require(took().isEmpty() && read(window).indexOf("restore=-1") >= 0, "already visible: no set");
        Pcm4acPairWindow.INSTANCE.close(Pcm4acPairWindow.STOPPED, "test", t3 + 1000L);
        require(took().isEmpty(), "already visible: nothing restored");
        Pcm4acPairWindow.accessibleMode(3, false, 1);

        // A CarPlay session ends the window; while one runs the row is busy and opens nothing.
        long t4 = t3 + 20000L;
        Pcm4acPairWindow.INSTANCE.open("stalk", t4);
        took();
        Pcm4acPairWindow.accessibleMode(4, false, 1);
        Pcm4acPairWindow.INSTANCE.session(2, true, t4 + 3000L);
        require(took().equals(java.util.Arrays.asList(new Integer[] { Integer.valueOf(3) })), "session restores 3");
        require(Pcm4acPairWindow.INSTANCE.view(t4 + 4000L)[0] == Pcm4acPairWindow.BUSY, "busy during session");
        Pcm4acPairWindow.accessibleMode(3, false, 1);
        Pcm4acPairWindow.INSTANCE.open("menu", t4 + 5000L);
        require(took().isEmpty() && Pcm4acPairWindow.INSTANCE.view(t4 + 5001L)[0] == Pcm4acPairWindow.BUSY, "no window during session");
        Pcm4acPairWindow.connection(2, 0, 1);
        Pcm4acPairWindow.connection(40, 2, 1);
        require(Pcm4acPairWindow.INSTANCE.view(t4 + 9000L)[0] == Pcm4acPairWindow.BUSY, "high device id counts");
        Pcm4acPairWindow.connection(40, 0, 1);
        require(Pcm4acPairWindow.INSTANCE.view(t4 + 30000L)[0] == Pcm4acPairWindow.IDLE, "idle after sessions end");

        // Wireless reset in progress: not opened.
        touch(resetting);
        Pcm4acPairWindow.INSTANCE.open("menu", t4 + 40000L);
        require(took().isEmpty() && Pcm4acPairWindow.INSTANCE.view(t4 + 40001L)[0] == Pcm4acPairWindow.UNAVAILABLE, "resetting blocks");
        resetting.delete();

        // setAccessibleMode throws: not opened, FAILED.
        failSet = true;
        Pcm4acPairWindow.INSTANCE.open("menu", t4 + 50000L);
        failSet = false;
        require(Pcm4acPairWindow.INSTANCE.view(t4 + 50001L)[0] == Pcm4acPairWindow.FAILED && !window.exists(), "DSI failure: failed, no file");

        // 0.6.16 r2: phones already bonded for calls. A is connected when the window
        // opens: one "pair" probe for it. B reconnects while the window is open: tagged,
        // and the window stays open. C reconnects after the window: no tag (the daemon
        // dials an untagged phone only when it is a known CarPlay phone).
        File probe = new File("/tmp/carplay_bt_probe");
        String a = "AA:BB:CC:00:00:01", b = "AA:BB:CC:00:00:02", c = "AA:BB:CC:00:00:03";
        Pcm4acBluetoothProbe.trustedDevices(new TrustedDevice[] { phone(a, 1), phone(b, 0), phone(c, 0) }, 1);
        probe.delete();
        long t5 = t4 + 60000L;
        Pcm4acPairWindow.INSTANCE.open("menu", t5);
        took();
        Pcm4acPairWindow.accessibleMode(4, false, 1);
        require(read(probe).startsWith(a + " ") && read(probe).endsWith(" pair\n"), "connected phone pair probe: " + read(probe));
        probe.delete();
        Pcm4acBluetoothProbe.trustedDevices(new TrustedDevice[] { phone(a, 1), phone(b, 1), phone(c, 0) }, 1);
        require(read(probe).startsWith(b + " ") && read(probe).endsWith(" pair\n"), "reconnect in window tagged: " + read(probe));
        require(phase() == Pcm4acPairWindow.OPEN, "reconnect keeps the window open");
        Pcm4acPairWindow.INSTANCE.close(Pcm4acPairWindow.STOPPED, "test", t5 + 2000L);
        took();
        Pcm4acPairWindow.accessibleMode(3, false, 1);
        probe.delete();
        Pcm4acBluetoothProbe.trustedDevices(new TrustedDevice[] { phone(a, 1), phone(b, 1), phone(c, 1) }, 1);
        require(read(probe).startsWith(c + " ") && !read(probe).endsWith(" pair\n"), "reconnect after the window untagged: " + read(probe));
        // Two phones connected at open: none chosen.
        probe.delete();
        Pcm4acPairWindow.INSTANCE.open("menu", t5 + 10000L);
        took();
        require(!probe.exists(), "several connected: no probe");
        Pcm4acPairWindow.INSTANCE.close(Pcm4acPairWindow.STOPPED, "test", t5 + 11000L);
        took();
        Pcm4acPairWindow.accessibleMode(3, false, 1);

        // The real timer: a window opened 178.5 s ago times out within about 2.5 s.
        long now = System.currentTimeMillis();
        Pcm4acPairWindow.INSTANCE.open("menu", now - Pcm4acPairWindow.WINDOW_MS + 1500L);
        took();
        Pcm4acPairWindow.accessibleMode(4, false, 1);
        long deadline = System.currentTimeMillis() + 15000L;   // an earlier timer may be in its 8 s result pause
        while (phase() == Pcm4acPairWindow.OPEN && System.currentTimeMillis() < deadline) Thread.sleep(100L);
        require(phase() == Pcm4acPairWindow.TIMEOUT, "timed out " + phase());
        require(took().equals(java.util.Arrays.asList(new Integer[] { Integer.valueOf(3) })) && !window.exists(), "timeout restores 3");
        Pcm4acPairWindow.listen(null);
        String text = read(log);
        require(text.indexOf("pair window open reason=stalk") >= 0 && text.indexOf("pair window closed: timed out") >= 0
            && text.indexOf("pair window closed: phone paired") >= 0, "log lines");
        require(!java.util.regex.Pattern.compile("[0-9A-Fa-f]{2}(:[0-9A-Fa-f]{2}){5}").matcher(text).find(), "no addresses in the log");

        if (args.length > 0) hooks(new JarFile(args[0]));
        System.out.println("Pcm4acPairWindowTest: ok (stale restore after HMI restart, unavailable/no Bluetooth/reset/session blocks, "
            + "short press and active device ignored, long press and page open visible 4 and restore 3, debounce, page stop, "
            + "bond ends the window and tags pair once, connected phone probed at open, reconnect in window tagged, bond while the PCM is visible tags pair, user visibility change kept, already visible untouched, session ends it, "
            + "DSI failure, real timer timeout" + (args.length > 0 ? "; SDSHMIListener and BTDSIController hooks in " + args[0] : "") + ")");
    }

    static void hooks(JarFile jar) throws Exception {
        require(jar.getJarEntry(PAIR + ".class") != null, "helper in jar");
        require(calls(jar, SDS, "keyPressed", "(III)V").indexOf(PAIR + ".sdsKey(Ljava/lang/Object;I)V") == 0, "voice key hook first");
        require(calls(jar, BTDSI, "updateAccessibleMode", "(IZI)V").indexOf(PAIR + ".accessibleMode(IZI)V") == 0, "mode hook first");
        require(calls(jar, BTDSI, "responseSetAccessibleMode", "(I)V").indexOf(PAIR + ".accessibleResponse(I)V") == 0, "response hook first");
    }

    static List<String> calls(JarFile jar, String owner, String name, String desc) throws Exception {
        JarEntry e = jar.getJarEntry(owner + ".class");
        require(e != null, "missing " + owner);
        InputStream in = jar.getInputStream(e);
        ClassNode c = new ClassNode();
        try { new ClassReader(in).accept(c, 0); } finally { in.close(); }
        require(c.version == 48, owner + " class version " + c.version);
        for (Object o : c.methods) {
            MethodNode m = (MethodNode) o;
            if (!m.name.equals(name) || !m.desc.equals(desc)) continue;
            List<String> out = new ArrayList<String>();
            for (AbstractInsnNode n : m.instructions.toArray()) {
                if (n instanceof MethodInsnNode) {
                    MethodInsnNode i = (MethodInsnNode) n;
                    out.add(i.owner + "." + i.name + i.desc);
                }
            }
            return out;
        }
        throw new AssertionError("missing " + owner + "." + name + desc);
    }
}
