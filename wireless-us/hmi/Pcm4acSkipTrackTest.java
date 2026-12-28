package local.pcm4;

import java.lang.reflect.Field;
import java.lang.reflect.Method;
import java.lang.reflect.Proxy;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import java.util.jar.JarFile;

import org.objectweb.asm.ClassReader;
import org.objectweb.asm.Opcodes;
import org.objectweb.asm.tree.AbstractInsnNode;
import org.objectweb.asm.tree.ClassNode;
import org.objectweb.asm.tree.MethodInsnNode;
import org.objectweb.asm.tree.MethodNode;

/**
 * 0.7.21 cluster skip tracker (PatchSkipTrack + Pcm4acCarplaySkip.track),
 * against the stock CN ServiceManagerAudio. Usage: Pcm4acSkipTrackTest out.jar
 */
public final class Pcm4acSkipTrackTest {
    static final String AUDIO = "de/audi/app/combi/bap/app/audio/ServiceManagerAudio";
    static final String TM = "de.audi.atip.interapp.combi.bap.audio.CombiBAPServiceTerminalModeListener";
    static final List<String> calls = new ArrayList<>();

    static void check(boolean condition, String what) {
        if (!condition) throw new AssertionError(what + " calls=" + calls);
        System.out.println("ok " + what);
    }

    static void bytecode(String jarPath) throws Exception {
        try (JarFile jar = new JarFile(jarPath)) {
            ClassNode node = new ClassNode();
            new ClassReader(jar.getInputStream(jar.getJarEntry(AUDIO + ".class"))).accept(node, 0);
            check(node.version == Opcodes.V1_4, "patched ServiceManagerAudio is a Java 1.4 class");
            int hooks = 0;
            for (MethodNode method : node.methods) {
                for (AbstractInsnNode insn = method.instructions.getFirst(); insn != null; insn = insn.getNext()) {
                    if (insn instanceof MethodInsnNode && ((MethodInsnNode) insn).owner.equals("local/pcm4/Pcm4acCarplaySkip")) {
                        check(method.name.equals("trackServices"), "track called from trackServices only");
                        check(((MethodInsnNode) insn).name.equals("track"), "the call is track()");
                        AbstractInsnNode next = insn.getNext();
                        check(next.getOpcode() == Opcodes.ASTORE, "track() result is the stored name list");
                        hooks++;
                    }
                }
            }
            check(hooks == 1, "one track() call");
        }
    }

    static void unit() {
        String[] six = { "a", "b", "c", "d", "e", "f" };
        String[] out = Pcm4acCarplaySkip.track(six);
        check(out.length == 7 && out[6].equals(TM) && Arrays.asList(out).subList(0, 6).equals(Arrays.asList(six)),
            "six names -> seven, TerminalMode listener last");
        check(Pcm4acCarplaySkip.track(out) == out, "already tracked: list unchanged");
        check(Pcm4acCarplaySkip.track(null) == null, "null list: unchanged");
    }

    /** The patched stock trackServices() against a recording BundleContext. */
    static void endToEnd() throws Exception {
        Class<?> audio = Class.forName(AUDIO.replace('/', '.'));
        Field unsafeField = Class.forName("sun.misc.Unsafe").getDeclaredField("theUnsafe");
        unsafeField.setAccessible(true);
        Object unsafe = unsafeField.get(null);
        Object manager = unsafe.getClass().getMethod("allocateInstance", Class.class).invoke(unsafe, audio);
        Class<?> bundleContext = Class.forName("org.osgi.framework.BundleContext");
        Object context = Proxy.newProxyInstance(Pcm4acSkipTrackTest.class.getClassLoader(), new Class<?>[] { bundleContext },
            (p, m, a) -> {
                StringBuilder line = new StringBuilder(m.getName());
                if (a != null) for (Object arg : a) line.append(' ').append(arg instanceof Object[] ? Arrays.toString((Object[]) arg) : String.valueOf(arg));
                calls.add(line.toString());
                Class<?> r = m.getReturnType();
                if (r == boolean.class) return Boolean.FALSE;
                if (r.isPrimitive() && r != void.class) return 0;
                return null;
            });
        Field field = null;
        for (Class<?> c = audio; c != null && field == null; c = c.getSuperclass()) {
            for (Field f : c.getDeclaredFields())
                if (f.getType() == bundleContext) field = f;
        }
        check(field != null, "ServiceManagerAudio has a BundleContext field");
        field.setAccessible(true);
        field.set(manager, context);
        Method track = audio.getMethod("trackServices");
        try {
            track.invoke(manager);
        } catch (java.lang.reflect.InvocationTargetException error) {
            System.out.println("trackServices stopped after the tracker setup: " + error.getCause());
        }
        // The stock tracker keeps the names it watches in svcInterfaces.
        Field trackerField = null;
        for (Class<?> c = audio; c != null && trackerField == null; c = c.getSuperclass()) {
            try {
                trackerField = c.getDeclaredField("serviceTracker");
            } catch (NoSuchFieldException ignored) {
                // inherited: look further up
            }
        }
        check(trackerField != null, "a serviceTracker field");
        trackerField.setAccessible(true);
        Object tracker = trackerField.get(manager);
        check(tracker != null, "trackServices created the tracker");
        Field interfaces = Class.forName("org.osgi.util.tracker.ServiceTracker").getDeclaredField("svcInterfaces");
        interfaces.setAccessible(true);
        List<String> names = Arrays.asList((String[]) interfaces.get(tracker));
        System.out.println("tracked: " + names);
        check(names.size() == 7, "the tracker watches seven names");
        check(names.contains("de.audi.atip.interapp.combi.bap.audio.CombiBAPServiceToneListener")
            && names.contains("de.audi.atip.interapp.ExternalKeyListener"), "the stock names are kept");
        check(names.contains(TM), "the tracker watches the TerminalMode listener");
    }

    public static void main(String[] args) throws Exception {
        bytecode(args[0]);
        unit();
        endToEnd();
        System.out.println("PASS skip tracker");
    }
}
