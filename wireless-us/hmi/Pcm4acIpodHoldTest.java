package local.pcm4;

import java.io.InputStream;
import java.lang.reflect.InvocationHandler;
import java.lang.reflect.Method;
import java.lang.reflect.Proxy;
import java.net.URL;
import java.net.URLClassLoader;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import java.util.jar.JarEntry;
import java.util.jar.JarFile;
import de.audi.app.media.source.ISource;
import de.audi.app.media.source.ISourceSlot;
import org.dsi.ifc.smartphoneintegration.Device;
import org.objectweb.asm.ClassReader;
import org.objectweb.asm.Type;
import org.objectweb.asm.tree.ClassNode;
import org.objectweb.asm.tree.MethodNode;
import org.objectweb.asm.tree.analysis.Analyzer;
import org.objectweb.asm.tree.analysis.SimpleVerifier;

/**
 * 0.7.14 host check of the iPod hold and the call flag hook.
 * Args: built add-on jar, stock jar (classpath: add-on jar, stock jar, ASM).
 */
public final class Pcm4acIpodHoldTest {
    private static void require(boolean result, String message) {
        if (!result) throw new AssertionError(message);
    }

    private static Object stub(Class type, final Object[][] answers) {
        return Proxy.newProxyInstance(type.getClassLoader(), new Class[] { type }, new InvocationHandler() {
            public Object invoke(Object self, Method method, Object[] args) {
                for (int i = 0; i < answers.length; i++) if (answers[i][0].equals(method.getName())) return answers[i][1];
                if (method.getName().equals("equals")) return Boolean.valueOf(self == args[0]);
                if (method.getName().equals("hashCode")) return Integer.valueOf(System.identityHashCode(self));
                if (method.getName().equals("toString")) return "stub";
                Class r = method.getReturnType();
                if (r == boolean.class) return Boolean.FALSE;
                if (r == int.class) return Integer.valueOf(0);
                if (r == long.class) return Long.valueOf(0);
                return null;
            }
        });
    }

    static ISourceSlot slot(int mediaType, boolean loading) {
        return (ISourceSlot) stub(ISourceSlot.class, new Object[][] {
            { "getMediaType", Integer.valueOf(mediaType) }, { "isLoading", Boolean.valueOf(loading) } });
    }

    /** 0.7.15: a context whose getSlot() (slot.getSource().getSlot(slot) in stock) gives the slot back. */
    static de.audi.app.media.source.ActivationContext activation(final int mediaType) {
        final ISourceSlot[] self = new ISourceSlot[1];
        final ISource owner = (ISource) Proxy.newProxyInstance(ISource.class.getClassLoader(), new Class[] { ISource.class },
            new InvocationHandler() { public Object invoke(Object p, Method m, Object[] a) {
                return m.getName().equals("getSlot") ? self[0] : null; } });
        self[0] = (ISourceSlot) stub(ISourceSlot.class, new Object[][] {
            { "getMediaType", Integer.valueOf(mediaType) }, { "getSource", owner } });
        return new de.audi.app.media.source.ActivationContext(self[0]);
    }

    static ISource source(int type, ISourceSlot[] slots) {
        List list = new ArrayList(Arrays.asList(slots));
        return (ISource) stub(ISource.class, new Object[][] { { "getSlots", list }, { "getType", Integer.valueOf(type) } });
    }

    private static byte[] read(JarFile jar, String name) throws Exception {
        JarEntry entry = jar.getJarEntry(name);
        require(entry != null, "missing " + name);
        try (InputStream stream = jar.getInputStream(entry)) {
            return stream.readAllBytes();
        }
    }

    public static void main(String[] args) throws Exception {
        ISource[] ipod = { source(10, new ISourceSlot[] { slot(24, true) }) };
        ISource[] stick = { source(10, new ISourceSlot[] { slot(1, true) }) };
        ISource[] mixed = { source(10, new ISourceSlot[] { slot(24, true), slot(1, true) }) };
        ISource[] settled = { source(10, new ISourceSlot[] { slot(24, false) }) };
        ISource[] bluetooth = { source(11, new ISourceSlot[0]) };
        ISource[] radio = { source(1, new ISourceSlot[0]) };

        // No wireless session: everything stock.
        require(!Pcm4acSmiProbe.wirelessActive(), "idle at start");
        require(!Pcm4acSmiProbe.holdIpodSwitch(ipod) && !Pcm4acSmiProbe.holdIpodBtSwitch(bluetooth), "no hold without wireless");

        // A wired (USB) CarPlay session is not wireless.
        Pcm4acSmiProbe.devices(new Device[] { new Device(15, "p", 1, "usb", 4) }, 1);
        Pcm4acSmiProbe.connection(15, 2, 2, 1);
        require(!Pcm4acSmiProbe.wirelessActive() && !Pcm4acSmiProbe.holdIpodSwitch(ipod), "wired session is not held");
        Pcm4acSmiProbe.connection(15, 0, 0, 1);

        // Wireless phone connected but not started: not yet held.
        Pcm4acSmiProbe.devices(new Device[] { new Device(15, "p", 1, "usb", 4), new Device(17, "p", 2, "wlan", 2) }, 1);
        Pcm4acSmiProbe.connection(17, 1, 2, 1);
        require(!Pcm4acSmiProbe.wirelessActive(), "connected is not started");

        // Wireless started: an iPod alone is held; anything else switches as stock.
        Pcm4acSmiProbe.connection(17, 2, 2, 1);
        require(Pcm4acSmiProbe.wirelessActive(), "wireless started");
        require(Pcm4acSmiProbe.holdIpodSwitch(ipod), "inserted iPod held during wireless CarPlay");
        require(!Pcm4acSmiProbe.holdIpodSwitch(stick), "USB stick switches as stock");
        require(!Pcm4acSmiProbe.holdIpodSwitch(mixed), "iPod plus other media switches as stock");
        require(!Pcm4acSmiProbe.holdIpodSwitch(settled), "no inserted slot: nothing to hold");
        require(!Pcm4acSmiProbe.holdIpodSwitch(null), "null list");
        require(Pcm4acSmiProbe.holdIpodBtSwitch(bluetooth) && Pcm4acSmiProbe.holdIpodBtSwitch(ipod), "Bluetooth-to-iPod move held");
        require(!Pcm4acSmiProbe.holdIpodBtSwitch(radio) && !Pcm4acSmiProbe.holdIpodBtSwitch(null), "other sources untouched");
        // A source whose slot list throws never breaks the stock method.
        ISource broken = (ISource) Proxy.newProxyInstance(ISource.class.getClassLoader(), new Class[] { ISource.class },
            new InvocationHandler() { public Object invoke(Object p, Method m, Object[] a) { throw new IllegalStateException("x"); } });
        require(!Pcm4acSmiProbe.holdIpodSwitch(new ISource[] { broken }), "errors keep stock");
        // 0.7.15: automatic re-activation of an iPod is held; other media and null are not.
        require(Pcm4acSmiProbe.holdIpodActivation(activation(24)),
                "iPod re-activation held during wireless CarPlay");
        require(!Pcm4acSmiProbe.holdIpodActivation(activation(1)),
                "other media re-activates as stock");
        require(!Pcm4acSmiProbe.holdIpodActivation(null), "null context");

        // Another device's update does not end the session; the wireless phone's own does.
        Pcm4acSmiProbe.connection(15, 0, 0, 1);
        require(Pcm4acSmiProbe.wirelessActive(), "other device update ignored");
        Pcm4acSmiProbe.connection(17, 3, 2, 1);
        require(!Pcm4acSmiProbe.wirelessActive() && !Pcm4acSmiProbe.holdIpodSwitch(ipod), "stopped: stock again");
        require(!Pcm4acSmiProbe.holdIpodActivation(activation(24)),
                "no re-activation hold without wireless");
        Pcm4acSmiProbe.connection(17, 2, 2, 1);
        Pcm4acSmiProbe.connection(17, 0, 0, 1);
        require(!Pcm4acSmiProbe.wirelessActive(), "disconnected: stock again");

        // Hooked classes in the built jar: routed, Java 1.4, type-check against stock.
        try (JarFile addon = new JarFile(args[0])) {
            ClassLoader loader = new URLClassLoader(new URL[] {
                new java.io.File(args[0]).toURI().toURL(), new java.io.File(args[1]).toURI().toURL() }, null);
            String[][] hooked = {
                { "de/audi/app/media/source/SourceController", "holdIpodSwitch", "holdIpodBtSwitch",
                  "checkAutomaticSourceChange", "ipodAMIandA2DPSwitch", "2" },
                { "de/audi/app/media/source/SourceController", "holdIpodActivation", "holdIpodActivation",
                  "slotsChanged", "reactivateSelectedSource", "2" },
                { "de/audi/app/phone/core/terminalmode/TelTerminalModeHandler", "telState", "telState",
                  "updateGlobalTelephoneStateProperty", "updateGlobalTelephoneStateProperty", "1" },
            };
            for (int i = 0; i < hooked.length; i++) {
                byte[] data = read(addon, hooked[i][0] + ".class");
                String text = new String(data, "ISO-8859-1");
                require(text.contains("local/pcm4/Pcm4acSmiProbe") && text.contains(hooked[i][1]) && text.contains(hooked[i][2]),
                        "not routed: " + hooked[i][0]);
                require((data[7] & 255) == 48, "J9 needs Java 1.4 (major 48) for " + hooked[i][0]);
                // Type-check the hooked methods against stock (other stock methods of
                // TelTerminalModeHandler use classes from other firmware jars).
                ClassNode node = new ClassNode();
                new ClassReader(data).accept(node, 0);
                int checked = 0;
                for (MethodNode method : node.methods) {
                    if (!method.name.equals(hooked[i][3]) && !method.name.equals(hooked[i][4])) continue;
                    SimpleVerifier verifier = new SimpleVerifier(Type.getObjectType(node.name),
                            Type.getObjectType(node.superName), null, false);
                    verifier.setClassLoader(loader);
                    new Analyzer<>(verifier).analyze(node.name, method);
                    checked++;
                }
                require(checked == Integer.parseInt(hooked[i][5]), "checked " + checked + " in " + hooked[i][0]);
            }
            require((read(addon, "local/pcm4/Pcm4acSmiProbe.class")[7] & 255) == 48, "probe is Java 1.4");
        }
        System.out.println("PASS: iPod hold (switch and re-activation) only during wireless CarPlay and only for an iPod; SourceController and TelTerminalModeHandler hooks type-check");
    }
}
