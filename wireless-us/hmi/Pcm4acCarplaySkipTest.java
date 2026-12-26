package local.pcm4;

import java.lang.reflect.InvocationHandler;
import java.lang.reflect.Method;
import java.lang.reflect.Proxy;
import java.util.ArrayList;
import java.util.List;
import java.util.jar.JarFile;

import org.objectweb.asm.ClassReader;
import org.objectweb.asm.Opcodes;
import org.objectweb.asm.tree.AbstractInsnNode;
import org.objectweb.asm.tree.ClassNode;
import org.objectweb.asm.tree.MethodInsnNode;
import org.objectweb.asm.tree.MethodNode;

import de.audi.app.terminalmode.IContext;
import de.audi.atip.interapp.combi.bap.audio.CombiBAPServiceTerminalModeListener;

/**
 * 0.7.17 cluster skip (PatchSkip + Pcm4acCarplaySkip), against the stock CN
 * classes. Usage: Pcm4acCarplaySkipTest out.jar
 */
public final class Pcm4acCarplaySkipTest {
    static final String COMBI = "de/audi/app/terminalmode/combi/TerminalModeBapCombi";
    static final String SKIP = "local/pcm4/Pcm4acCarplaySkip";
    static final List<String> calls = new ArrayList<>();
    static final List<Object> registered = new ArrayList<>();

    /** Stands in for the cluster's TerminalMode connector (AbstractAppConnectorAudio.skipResult). */
    public static final class Connector {
        public void skipResult(boolean result) {
            calls.add("skipResult " + result);
        }
    }

    /** Stands in for TerminalModeBapCombi: the field the listener reads. */
    static final class Owner {
        private volatile Object bapService;
    }

    static void check(boolean condition, String what) {
        if (!condition) throw new AssertionError(what + " calls=" + calls);
        System.out.println("ok " + what);
    }

    static Object proxy(Class<?> type, InvocationHandler handler) {
        return Proxy.newProxyInstance(Pcm4acCarplaySkipTest.class.getClassLoader(), new Class<?>[] { type }, handler);
    }

    static IContext context(boolean playerFails) throws Exception {
        Class<?> player = Class.forName("de.audi.app.terminalmode.smartphone.IPlayerModificationListener");
        Class<?> manager = Class.forName("de.audi.app.terminalmode.smartphone.IDSISmartphoneManager");
        Class<?> services = Class.forName("de.audi.app.terminalmode.osgi.IServiceManager");
        Object playerProxy = proxy(player, (p, m, a) -> {
            if (playerFails) throw new IllegalStateException("no phone");
            calls.add(m.getName() + " " + a[0] + " " + a[1]);
            return null;
        });
        Object managerProxy = proxy(manager, (p, m, a) -> m.getName().equals("getPlayerModificationListener") ? playerProxy : null);
        Object servicesProxy = proxy(services, (p, m, a) -> {
            if (m.getName().equals("registerService")) {
                check(a[0] == CombiBAPServiceTerminalModeListener.class, "registered as CombiBAPServiceTerminalModeListener");
                registered.add(a[1]);
            }
            return null;
        });
        return (IContext) proxy(IContext.class, (p, m, a) -> {
            if (m.getName().equals("getServiceManager")) return servicesProxy;
            if (m.getName().equals("getSmartphoneDSIManager")) return managerProxy;
            return null;
        });
    }

    static void bytecode(String jarPath) throws Exception {
        try (JarFile jar = new JarFile(jarPath)) {
            ClassNode node = new ClassNode();
            new ClassReader(jar.getInputStream(jar.getJarEntry(COMBI + ".class"))).accept(node, 0);
            int calls = 0;
            boolean last = false;
            for (MethodNode method : node.methods) {
                if (!method.name.equals("init")) continue;
                for (AbstractInsnNode insn = method.instructions.getFirst(); insn != null; insn = insn.getNext()) {
                    if (insn instanceof MethodInsnNode && ((MethodInsnNode) insn).owner.equals(SKIP)) {
                        calls++;
                        last = insn.getNext().getOpcode() == Opcodes.RETURN;
                    }
                }
            }
            check(calls == 1 && last, "init() calls register once, right before its return");
            check(node.version == Opcodes.V1_4, "patched class written as Java 1.4");
            check(jar.getJarEntry(SKIP + ".class") != null, "listener class in the add-on");
        }
    }

    public static void main(String[] args) throws Exception {
        bytecode(args[0]);
        Class.forName(COMBI.replace('/', '.'), true, Pcm4acCarplaySkipTest.class.getClassLoader()).getDeclaredMethods();
        check(true, "patched TerminalModeBapCombi loads and verifies");

        // A phone and a cluster connector: next and previous reach the player, the cluster gets its answer.
        Owner owner = new Owner();
        owner.bapService = new Connector();
        IContext context = context(false);
        Pcm4acCarplaySkip.register(context, owner);
        Pcm4acCarplaySkip.register(context, owner);
        check(registered.size() == 1, "registered once");
        CombiBAPServiceTerminalModeListener listener = (CombiBAPServiceTerminalModeListener) registered.get(0);
        listener.skip(1);
        listener.skip(-2);
        check(calls.equals(List.of("skip true 1", "skipResult true", "skip false 2", "skipResult true")), "next and previous with answer");

        // Other cluster commands do nothing, as in the later firmware.
        calls.clear();
        listener.startSeek(0);
        listener.cancelSeek();
        listener.switchSource(37, 0, 0);
        listener.activateSource(37);
        check(calls.isEmpty(), "other commands ignored");

        // The cluster connector not up yet: the skip still goes out, nothing throws.
        calls.clear();
        owner.bapService = null;
        listener.skip(1);
        check(calls.equals(List.of("skip true 1")), "no connector: skip only");

        // A connector without skipResult (stock NullCombiBAPService): skip only.
        calls.clear();
        owner.bapService = new Object();
        listener.skip(1);
        check(calls.equals(List.of("skip true 1")), "connector without skipResult: skip only");

        // The player throws: the cluster gets a false answer, nothing escapes.
        calls.clear();
        owner.bapService = new Connector();
        Method skip = Pcm4acCarplaySkip.class.getDeclaredMethod("skip", int.class);
        java.lang.reflect.Constructor<Pcm4acCarplaySkip> make =
            Pcm4acCarplaySkip.class.getDeclaredConstructor(IContext.class, Object.class);
        make.setAccessible(true);
        skip.invoke(make.newInstance(context(true), owner), 1);
        check(calls.equals(List.of("skipResult false")), "player failure: false answer");
        System.out.println("Pcm4acCarplaySkipTest: all passed");
    }
}
