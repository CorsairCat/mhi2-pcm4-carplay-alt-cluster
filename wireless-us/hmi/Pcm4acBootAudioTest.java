package local.pcm4;

import java.io.InputStream;
import java.io.PrintWriter;
import java.io.StringWriter;
import java.util.ArrayList;
import java.util.List;
import java.util.jar.JarEntry;
import java.util.jar.JarFile;
import org.objectweb.asm.ClassReader;
import org.objectweb.asm.Opcodes;
import org.objectweb.asm.tree.AbstractInsnNode;
import org.objectweb.asm.tree.ClassNode;
import org.objectweb.asm.tree.MethodInsnNode;
import org.objectweb.asm.tree.MethodNode;
import org.objectweb.asm.util.CheckClassAdapter;

/** Host check (0.6.15): boot-audio decisions, and the patched bytecode in a built add-on jar. */
public final class Pcm4acBootAudioTest implements Opcodes {
    static final String LMH = "de/audi/atip/startup/LastmodeHandler";
    static final String LISTENER = "de/audi/app/terminalmode/combi/TerminalModeBapCombi$AudioStateListener";
    static final String CONTROL = "de/audi/app/terminalmode/device/TMDeviceControl";
    static final String HELPER = "local/pcm4/Pcm4acBootAudio";

    static void require(boolean ok, String message) {
        if (!ok) throw new AssertionError(message);
    }

    static byte[] read(JarFile jar, String name) throws Exception {
        JarEntry e = jar.getJarEntry(name);
        require(e != null, "missing " + name);
        InputStream in = jar.getInputStream(e);
        try {
            java.io.ByteArrayOutputStream out = new java.io.ByteArrayOutputStream();
            byte[] b = new byte[8192];
            for (int n; (n = in.read(b)) > 0;) out.write(b, 0, n);
            return out.toByteArray();
        } finally {
            in.close();
        }
    }

    static ClassNode node(byte[] b) {
        ClassNode c = new ClassNode();
        new ClassReader(b).accept(c, 0);
        return c;
    }

    static MethodNode method(ClassNode c, String name, String desc) {
        for (MethodNode m : c.methods) if (m.name.equals(name) && m.desc.equals(desc)) return m;
        throw new AssertionError("missing " + c.name + "." + name);
    }

    static List<String> calls(MethodNode m) {
        List<String> out = new ArrayList<String>();
        for (AbstractInsnNode n : m.instructions.toArray()) {
            if (n instanceof MethodInsnNode) {
                MethodInsnNode c = (MethodInsnNode) n;
                out.add(c.owner + "." + c.name + c.desc);
            }
        }
        return out;
    }

    static void decisions() {
        int set = Pcm4acBootAudio.MARKER_SET, clear = Pcm4acBootAudio.MARKER_CLEAR, missing = Pcm4acBootAudio.MISSING;
        // A: only 48/43 with the marker set change.
        require(Pcm4acBootAudio.decide(48, set, 2, true) == 2, "48 + marker -> lastAudioContext");
        require(Pcm4acBootAudio.decide(43, set, 2, true) == 2, "43 + marker -> lastAudioContext");
        require(Pcm4acBootAudio.decide(48, set, 2, false) == 1, "invalid lastAudioContext -> radio");
        require(Pcm4acBootAudio.decide(48, set, 48, true) == 1, "lastAudioContext CarPlay -> radio");
        require(Pcm4acBootAudio.decide(48, set, 43, true) == 1, "lastAudioContext CarPlay screen -> radio");
        require(Pcm4acBootAudio.decide(48, set, -1, true) == 1, "lastAudioContext none -> radio");
        require(Pcm4acBootAudio.decide(48, set, missing, false) == 1, "lastAudioContext unreadable -> radio");
        require(Pcm4acBootAudio.decide(48, clear, 2, true) == 48, "marker clear -> stock");
        require(Pcm4acBootAudio.decide(48, missing, 2, true) == 48, "marker unreadable -> stock");
        require(Pcm4acBootAudio.decide(48, 12345, 2, true) == 48, "marker foreign value -> stock");
        require(Pcm4acBootAudio.decide(1, set, 2, true) == 1, "radio stays");
        require(Pcm4acBootAudio.decide(2, set, 1, true) == 2, "media stays");
        // Marker.
        require(Pcm4acBootAudio.markerFor(true, true, false) == set, "wireless focus sets");
        require(Pcm4acBootAudio.markerFor(true, true, true) == set, "wireless live wins");
        require(Pcm4acBootAudio.markerFor(true, false, true) == clear, "wired focus clears");
        require(Pcm4acBootAudio.markerFor(true, false, false) == missing, "focus without a session leaves it");
        require(Pcm4acBootAudio.markerFor(false, true, false) == clear, "focus lost clears");
        // B: first focus only, no session, marker set.
        require(Pcm4acBootAudio.releaseNow(true, true, false, set), "B releases");
        require(!Pcm4acBootAudio.releaseNow(true, false, false, set), "B only on the first focus");
        require(!Pcm4acBootAudio.releaseNow(true, true, true, set), "B off after a session");
        require(!Pcm4acBootAudio.releaseNow(true, true, false, clear), "B needs the marker");
        require(!Pcm4acBootAudio.releaseNow(true, true, false, missing), "B: unreadable marker -> stock");
        require(!Pcm4acBootAudio.releaseNow(false, true, false, set), "B only on focus gained");
        // S (0.7.11): a saved CarPlay screen starts on Home; everything else stays.
        require(Pcm4acBootAudio.decideScreen(43) == 40, "CarPlay screen -> Home");
        require(Pcm4acBootAudio.decideScreen(40) == 40, "Home stays");
        require(Pcm4acBootAudio.decideScreen(7) == 7, "Car stays");
        require(Pcm4acBootAudio.decideScreen(1) == 1, "radio stays");
        require(Pcm4acBootAudio.decideScreen(48) == 48, "CarPlay audio id is not a screen remap");
        require(Pcm4acBootAudio.decideScreen(-1) == -1, "none stays");
        // E (0.8.5-rc4): Home only for the last session ending on the CarPlay screen during start-up.
        require(Pcm4acBootAudio.homeOnEnd(true, true, 43), "start-up finished, still on CarPlay -> Home");
        require(!Pcm4acBootAudio.homeOnEnd(true, false, 43), "start-up still running: the filter would discard it");
        require(!Pcm4acBootAudio.homeOnEnd(true, true, 40), "already Home");
        require(!Pcm4acBootAudio.homeOnEnd(true, true, 7), "another screen stays");
        require(!Pcm4acBootAudio.homeOnEnd(false, true, 43), "a session is live again");
        require(Pcm4acBootAudio.NS == 20547 && Pcm4acBootAudio.MARKER_KEY == 1295253508, "marker key");
        require(Pcm4acBootAudio.ENABLED.getPath().equals("/mnt/app/root/pcm4-wireless/pcm4ac-boot-audio-handback"), "gate path");
        System.out.println("PASS: boot audio decisions (A, S, marker, B)");
    }

    static void verify(ClassNode c, byte[] bytes) {
        StringWriter s = new StringWriter();
        CheckClassAdapter.verify(new ClassReader(bytes), false, new PrintWriter(s));
        require(s.toString().length() == 0, c.name + " does not verify:\n" + s);
        require(c.version == V1_4, c.name + " is not Java 1.4");
    }

    static void bytecode(String addon, String stockJar) throws Exception {
        JarFile jar = new JarFile(addon);
        JarFile stock = new JarFile(stockJar);
        try {
            byte[] lb = read(jar, LMH + ".class");
            ClassNode patched = node(lb), original = node(read(stock, LMH + ".class"));
            verify(patched, lb);
            List<String> restore = calls(method(patched, "restoreLastmode", "()V"));
            List<String> before = calls(method(original, "restoreLastmode", "()V"));
            String hook = LMH + ".pcm4BootAudio(IL" + LMH + ";)I";
            String repair = LMH + ".checkAndRepairLastMode(II)L" + LMH + "$LastmodeData;";
            int at = restore.indexOf(hook);
            require(at > 0 && restore.get(at - 1).equals("de/audi/atip/startup/LastmodeStorage.getLastmodeAudio()I")
                && restore.get(at + 1).equals(repair), "restoreLastmode: hook not between getLastmodeAudio and repair");
            String screenHook = LMH + ".pcm4BootScreen(I)I";
            int sat = restore.indexOf(screenHook);
            require(sat > 0 && restore.lastIndexOf(screenHook) == sat
                && restore.get(sat - 1).equals("de/audi/atip/startup/LastmodeStorage.getLastmode()I")
                && restore.get(sat + 1).equals("de/audi/atip/startup/LastmodeStorage.getLastmodeAudio()I"),
                "restoreLastmode: screen hook not right after the repair call's getLastmode()");
            List<String> without = new ArrayList<String>(restore);
            without.remove(at);
            without.remove(sat);
            require(without.equals(before), "restoreLastmode: other calls changed");
            int methods = 0;
            for (MethodNode m : original.methods) {
                if (m.name.equals("restoreLastmode")) continue;
                MethodNode p = method(patched, m.name, m.desc);
                require(calls(p).equals(calls(m)) && p.instructions.size() == m.instructions.size(),
                    "stock method changed: " + m.name + m.desc);
                methods++;
            }
            require(patched.methods.size() == original.methods.size() + 2, "only pcm4BootAudio and pcm4BootScreen added");
            MethodNode screenAdded = method(patched, "pcm4BootScreen", "(I)I");
            require((screenAdded.access & (ACC_PRIVATE | ACC_STATIC)) == (ACC_PRIVATE | ACC_STATIC)
                && screenAdded.tryCatchBlocks.size() == 1 && "java/lang/Throwable".equals(screenAdded.tryCatchBlocks.get(0).type)
                && calls(screenAdded).contains(HELPER + ".screen(I)I"), "pcm4BootScreen is private static, catches Throwable, calls screen");
            MethodNode added = method(patched, "pcm4BootAudio", "(IL" + LMH + ";)I");
            require((added.access & (ACC_PRIVATE | ACC_STATIC)) == (ACC_PRIVATE | ACC_STATIC)
                && added.tryCatchBlocks.size() == 1 && "java/lang/Throwable".equals(added.tryCatchBlocks.get(0).type),
                "pcm4BootAudio is private static and catches Throwable");
            require(calls(added).contains(HELPER + ".boot(ILde/audi/atip/base/FwServices;L" + LMH + ";)I"), "boot call");
            int writeRepairs = 0;
            for (String call : calls(method(patched, "writePersistentLastMode", descOf(original, "writePersistentLastMode")))) {
                if (call.equals(repair)) writeRepairs++;
            }
            require(writeRepairs == 1, "writePersistentLastMode keeps its stock repair call");

            byte[] fb = read(jar, LISTENER + ".class");
            ClassNode listener = node(fb);
            verify(listener, fb);
            List<String> focus = calls(method(listener, "audioFocusChanged", "(Z)V"));
            require(focus.contains(HELPER + ".focus(ZLde/audi/app/terminalmode/IContext;)V")
                && focus.contains("local/pcm4/Pcm4acSmiProbe.npFocus(Z)V"), "focus hook next to the PatchSmi probe");

            byte[] cb = read(jar, CONTROL + ".class");
            ClassNode control = node(cb);
            verify(control, cb);
            List<String> dsi = calls(method(control, "setConnectionStateByDSIState", "(I)V"));
            require(dsi.contains(HELPER + ".dsi(L" + CONTROL + ";I)V") && dsi.contains("local/pcm4/Pcm4acWirelessFix.observe("
                + "L" + CONTROL + ";Lde/audi/atip/utils/statemachine/StateMachine;I)V"), "session hook next to Pcm4acWirelessFix.observe");

            byte[] hb = read(jar, HELPER + ".class");
            require((hb[7] & 255) == 48, "Pcm4acBootAudio is not Java 1.4");
            System.out.println("PASS: " + addon + " LastmodeHandler (" + methods + " stock methods unchanged), focus and session hooks");
        } finally {
            jar.close();
            stock.close();
        }
    }

    static String descOf(ClassNode c, String name) {
        String found = null;
        for (MethodNode m : c.methods) {
            if (m.name.equals(name)) {
                require(found == null, "overloaded " + name);
                found = m.desc;
            }
        }
        require(found != null, "missing " + name);
        return found;
    }

    public static void main(String[] args) throws Exception {
        decisions();
        if (args.length == 2) bytecode(args[0], args[1]);
    }
}
