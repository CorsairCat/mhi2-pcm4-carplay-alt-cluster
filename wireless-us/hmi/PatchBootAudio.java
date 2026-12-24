import java.io.InputStream;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.Paths;
import java.nio.file.StandardOpenOption;
import java.security.MessageDigest;
import java.util.ArrayList;
import java.util.Enumeration;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.jar.JarEntry;
import java.util.jar.JarFile;
import java.util.jar.JarOutputStream;
import java.util.zip.ZipEntry;
import org.objectweb.asm.ClassReader;
import org.objectweb.asm.ClassWriter;
import org.objectweb.asm.Opcodes;
import org.objectweb.asm.tree.*;
import org.objectweb.asm.tree.analysis.Analyzer;
import org.objectweb.asm.tree.analysis.BasicVerifier;

/**
 * Wireless CarPlay audio (48) boot hand-back. 0.6.15: the MU0815 HMI add-on;
 * 0.7.5: every add-on (the MU1476 code family starts up through the same
 * LastmodeHandler and StartupState classes, byte for byte).
 *
 *   PatchBootAudio stock.jar input-addon.jar helper-classes-dir output.jar
 *
 * input-addon.jar is the PatchSmi output. Three classes change:
 *  - de/audi/atip/startup/LastmodeHandler (from stock.jar, pinned): in
 *    restoreLastmode() only, the saved audio passed to checkAndRepairLastMode
 *    goes through a new private static pcm4BootAudio(I, LastmodeHandler)
 *    first, which calls local.pcm4.Pcm4acBootAudio.boot inside try/catch
 *    (Throwable: the saved value). 0.7.11: the saved screen app (the first
 *    argument, LastmodeStorage.getLastmode()) likewise goes through
 *    pcm4BootScreen(I), which calls Pcm4acBootAudio.screen. The writePersistentLastMode call of
 *    checkAndRepairLastMode is left alone.
 *  - TerminalModeBapCombi$AudioStateListener.audioFocusChanged(Z) and
 *    TMDeviceControl.setConnectionStateByDSIState(I) (the PatchSmi classes,
 *    whose stock bytes are pinned): Pcm4acBootAudio.focus / dsi at method entry.
 *    TMDeviceControl has one pin per code family (MU0815, MU1476), the same two
 *    as PatchSmi / PatchUsSmi; the other two classes are the same in both.
 * Nothing else in the add-on changes; Pcm4acBootAudio*.class is added.
 */
public final class PatchBootAudio implements Opcodes {
    static final String HELPER = "local/pcm4/Pcm4acBootAudio";
    static final String LMH = "de/audi/atip/startup/LastmodeHandler";
    static final String LMS = "de/audi/atip/startup/LastmodeStorage";
    static final String SMGR = "de/audi/atip/startup/StartupManager";
    static final String FWS = "de/audi/atip/base/FwServices";
    static final String TM = "de/audi/app/terminalmode/";
    static final String LISTENER = TM + "combi/TerminalModeBapCombi$AudioStateListener";
    static final String COMBI = TM + "combi/TerminalModeBapCombi";
    static final String CONTROL = TM + "device/TMDeviceControl";
    static final String ICONTEXT = TM + "IContext";

    static final Map<String, String> STOCK = new LinkedHashMap<>();
    static {
        STOCK.put(LMH, "b68f9737ebf7634d1d3f1fa1f65d945a2ab857c58ae74da6d4bf9b2fd8b02112");
        // Same pins as PatchSmi (the input add-on carries its patched versions).
        STOCK.put(LISTENER, "3465dccfaadaf2b5e079808dcc6bb98f1fbb0cd3759702e7ef23eff86cbd9337");
        STOCK.put(CONTROL, "86c4f9e4fa425690f6463f2ea9d73f528cbdc3c09402a22341270910ba90b310");
    }
    /** TMDeviceControl in the MU1476 code family (PatchUsSmi's pin for the same class). */
    static final String CONTROL_MU1476 = "1138e42093792bd12b1a78ec096bb58bcc6a1ac35a2ae30d4a9c7b5797498c39";

    static void check(boolean ok, String message) {
        if (!ok) throw new IllegalArgumentException(message);
    }

    static byte[] read(JarFile jar, String name) throws Exception {
        JarEntry entry = jar.getJarEntry(name);
        check(entry != null, "missing " + name);
        try (InputStream in = jar.getInputStream(entry)) {
            java.io.ByteArrayOutputStream out = new java.io.ByteArrayOutputStream();
            byte[] buffer = new byte[8192];
            for (int n; (n = in.read(buffer)) > 0;) out.write(buffer, 0, n);
            return out.toByteArray();
        }
    }

    static String sha256(byte[] data) throws Exception {
        StringBuilder s = new StringBuilder();
        for (byte b : MessageDigest.getInstance("SHA-256").digest(data)) s.append(String.format("%02x", b & 255));
        return s.toString();
    }

    static ClassNode node(byte[] bytes) {
        ClassNode c = new ClassNode();
        new ClassReader(bytes).accept(c, 0);
        return c;
    }

    static MethodNode method(ClassNode c, String name, String desc) {
        MethodNode found = null;
        for (MethodNode m : c.methods) {
            if (m.name.equals(name) && m.desc.equals(desc)) {
                check(found == null, "duplicate " + name + desc + " in " + c.name);
                found = m;
            }
        }
        check(found != null, "missing " + name + desc + " in " + c.name);
        return found;
    }

    static AbstractInsnNode real(AbstractInsnNode n, boolean back) {
        while (n != null && n.getOpcode() < 0) n = back ? n.getPrevious() : n.getNext();
        return n;
    }

    static boolean isCall(AbstractInsnNode n, int op, String owner, String name, String desc) {
        return n instanceof MethodInsnNode && n.getOpcode() == op && ((MethodInsnNode) n).owner.equals(owner)
            && ((MethodInsnNode) n).name.equals(name) && ((MethodInsnNode) n).desc.equals(desc);
    }

    /** Each accessor must be: aload 0, getfield owner.field, areturn. */
    static void checkAccessor(ClassNode c, String name, String desc, String field) {
        MethodNode m = method(c, name, desc);
        List<AbstractInsnNode> code = new ArrayList<>();
        for (AbstractInsnNode n : m.instructions.toArray()) if (n.getOpcode() > NOP) code.add(n);
        check(code.size() == 3 && code.get(0).getOpcode() == ALOAD && ((VarInsnNode) code.get(0)).var == 0
            && code.get(1).getOpcode() == GETFIELD && ((FieldInsnNode) code.get(1)).owner.equals(c.name)
            && ((FieldInsnNode) code.get(1)).name.equals(field) && code.get(2).getOpcode() == ARETURN,
            "unexpected accessor " + c.name + "." + name);
    }

    static byte[] finish(ClassNode c) throws Exception {
        for (MethodNode m : c.methods) {
            for (AbstractInsnNode n : m.instructions.toArray()) {
                check(!(n instanceof LdcInsnNode && ((LdcInsnNode) n).cst instanceof org.objectweb.asm.Type),
                    "class literal needs Java 5 in " + c.name + "." + m.name);
            }
            m.maxStack = Math.max(m.maxStack, 8);
            new Analyzer<>(new BasicVerifier()).analyze(c.name, m);
        }
        // As PatchSmi: the car's J9 loads add-on classes as Java 1.4.
        c.version = V1_4;
        ClassWriter w = new ClassWriter(ClassWriter.COMPUTE_MAXS);
        c.accept(w);
        return w.toByteArray();
    }

    static byte[] patchLastmode(byte[] stock) throws Exception {
        check(STOCK.get(LMH).equals(sha256(stock)), "unexpected stock LastmodeHandler");
        ClassNode c = node(stock);
        check(c.version >= 46 && c.version <= 49, "LastmodeHandler version " + c.version);
        // Stock accessors the new method relies on.
        method(c, "getStartupManager", "()L" + SMGR + ";");
        method(c, "isValidAudioLastmode", "(I)Z");
        String repairDesc = "(II)L" + LMH + "$LastmodeData;";
        int allSites = 0;
        for (MethodNode m : c.methods) {
            for (AbstractInsnNode n : m.instructions.toArray()) {
                if (isCall(n, INVOKESPECIAL, LMH, "checkAndRepairLastMode", repairDesc)) allSites++;
            }
        }
        check(allSites == 2, "expected 2 checkAndRepairLastMode calls, found " + allSites);
        MethodNode restore = method(c, "restoreLastmode", "()V");
        int sites = 0;
        for (AbstractInsnNode n : restore.instructions.toArray()) {
            if (!isCall(n, INVOKESPECIAL, LMH, "checkAndRepairLastMode", repairDesc)) continue;
            AbstractInsnNode audio = real(n.getPrevious(), true);
            check(isCall(audio, INVOKEVIRTUAL, LMS, "getLastmodeAudio", "()I"), "audio argument is not getLastmodeAudio()");
            AbstractInsnNode storage = real(audio.getPrevious(), true);
            AbstractInsnNode self = real(storage.getPrevious(), true);
            AbstractInsnNode screen = real(self.getPrevious(), true);
            check(storage instanceof FieldInsnNode && storage.getOpcode() == GETFIELD
                && ((FieldInsnNode) storage).name.equals("lastmodeStorage") && self.getOpcode() == ALOAD
                && ((VarInsnNode) self).var == 0, "audio argument is not this.lastmodeStorage.getLastmodeAudio()");
            check(isCall(screen, INVOKEVIRTUAL, LMS, "getLastmode", "()I"), "screen argument is not getLastmode()");
            restore.instructions.insert(screen, new MethodInsnNode(INVOKESTATIC, LMH, "pcm4BootScreen", "(I)I", false));
            InsnList hook = new InsnList();
            hook.add(new VarInsnNode(ALOAD, 0));
            hook.add(new MethodInsnNode(INVOKESTATIC, LMH, "pcm4BootAudio", "(IL" + LMH + ";)I", false));
            restore.instructions.insertBefore(n, hook);
            sites++;
        }
        check(sites == 1, "expected 1 restoreLastmode site, found " + sites);
        for (MethodNode m : c.methods) {
            check(!m.name.equals("pcm4BootAudio") && !m.name.equals("pcm4BootScreen"), "already patched");
        }

        MethodNode added = new MethodNode(ACC_PRIVATE | ACC_STATIC, "pcm4BootAudio", "(IL" + LMH + ";)I", null, null);
        LabelNode start = new LabelNode(), end = new LabelNode(), caught = new LabelNode();
        InsnList code = added.instructions;
        code.add(start);
        code.add(new VarInsnNode(ILOAD, 0));
        code.add(new VarInsnNode(ALOAD, 1));
        code.add(new MethodInsnNode(INVOKEVIRTUAL, LMH, "getStartupManager", "()L" + SMGR + ";", false));
        code.add(new MethodInsnNode(INVOKEVIRTUAL, SMGR, "getFwServices", "()L" + FWS + ";", false));
        code.add(new VarInsnNode(ALOAD, 1));
        code.add(new MethodInsnNode(INVOKESTATIC, HELPER, "boot", "(IL" + FWS + ";L" + LMH + ";)I", false));
        code.add(end);
        code.add(new InsnNode(IRETURN));
        code.add(caught);
        code.add(new InsnNode(POP));
        code.add(new VarInsnNode(ILOAD, 0));
        code.add(new InsnNode(IRETURN));
        added.tryCatchBlocks.add(new TryCatchBlockNode(start, end, caught, "java/lang/Throwable"));
        added.maxLocals = 2;
        added.maxStack = 4;
        c.methods.add(added);

        MethodNode screenHook = new MethodNode(ACC_PRIVATE | ACC_STATIC, "pcm4BootScreen", "(I)I", null, null);
        LabelNode s0 = new LabelNode(), s1 = new LabelNode(), s2 = new LabelNode();
        InsnList sc = screenHook.instructions;
        sc.add(s0);
        sc.add(new VarInsnNode(ILOAD, 0));
        sc.add(new MethodInsnNode(INVOKESTATIC, HELPER, "screen", "(I)I", false));
        sc.add(s1);
        sc.add(new InsnNode(IRETURN));
        sc.add(s2);
        sc.add(new InsnNode(POP));
        sc.add(new VarInsnNode(ILOAD, 0));
        sc.add(new InsnNode(IRETURN));
        screenHook.tryCatchBlocks.add(new TryCatchBlockNode(s0, s1, s2, "java/lang/Throwable"));
        screenHook.maxLocals = 1;
        screenHook.maxStack = 2;
        c.methods.add(screenHook);
        return finish(c);
    }

    /** Insert at entry of a class the input add-on already carries (PatchSmi output). */
    static byte[] patchEntry(byte[] stock, byte[] input, String name, String desc, InsnList hook) throws Exception {
        ClassNode c = node(input);
        check(c.version == V1_4, c.name + " in the input add-on is not the PatchSmi output");
        MethodNode m = method(c, name, desc);
        for (AbstractInsnNode n : m.instructions.toArray()) {
            check(!(n instanceof MethodInsnNode && ((MethodInsnNode) n).owner.equals(HELPER)), "already patched " + c.name);
        }
        m.instructions.insert(hook);
        return finish(c);
    }

    public static void main(String[] a) throws Exception {
        check(a.length == 4, "stock.jar input-addon.jar helper-classes-dir output.jar");
        Path output = Paths.get(a[3]);
        check(!Files.exists(output), "output exists");
        Map<String, byte[]> patched = new LinkedHashMap<>();
        try (JarFile stock = new JarFile(a[0]); JarFile input = new JarFile(a[1])) {
            patched.put(LMH, patchLastmode(read(stock, LMH + ".class")));
            check(input.getJarEntry(LMH + ".class") == null, "input add-on already shadows LastmodeHandler");

            byte[] listenerStock = read(stock, LISTENER + ".class");
            check(STOCK.get(LISTENER).equals(sha256(listenerStock)), "unexpected stock " + LISTENER);
            checkAccessor(node(read(stock, COMBI + ".class")), "access$800", "(L" + COMBI + ";)L" + ICONTEXT + ";", "context");
            InsnList focus = new InsnList();
            focus.add(new VarInsnNode(ILOAD, 1));
            focus.add(new VarInsnNode(ALOAD, 0));
            focus.add(new FieldInsnNode(GETFIELD, LISTENER, "this$0", "L" + COMBI + ";"));
            focus.add(new MethodInsnNode(INVOKESTATIC, COMBI, "access$800", "(L" + COMBI + ";)L" + ICONTEXT + ";", false));
            focus.add(new MethodInsnNode(INVOKESTATIC, HELPER, "focus", "(ZL" + ICONTEXT + ";)V", false));
            patched.put(LISTENER, patchEntry(listenerStock, read(input, LISTENER + ".class"), "audioFocusChanged", "(Z)V", focus));

            String controlPin = STOCK.get(CONTROL);
            byte[] controlStock = read(stock, CONTROL + ".class");
            String controlSha = sha256(controlStock);
            check(controlPin != null && (controlPin.equals(controlSha) || CONTROL_MU1476.equals(controlSha)),
                "unexpected stock " + CONTROL);
            InsnList dsi = new InsnList();
            dsi.add(new VarInsnNode(ALOAD, 0));
            dsi.add(new VarInsnNode(ILOAD, 1));
            dsi.add(new MethodInsnNode(INVOKESTATIC, HELPER, "dsi", "(L" + CONTROL + ";I)V", false));
            patched.put(CONTROL, patchEntry(controlStock, read(input, CONTROL + ".class"), "setConnectionStateByDSIState", "(I)V", dsi));

            List<Path> helpers = new ArrayList<>();
            try (java.util.stream.Stream<Path> files = Files.list(Paths.get(a[2], "local", "pcm4"))) {
                files.filter(p -> {
                    String f = p.getFileName().toString();
                    return f.equals("Pcm4acBootAudio.class") || (f.startsWith("Pcm4acBootAudio$") && f.endsWith(".class"));
                }).sorted().forEach(helpers::add);
            }
            check(!helpers.isEmpty(), "Pcm4acBootAudio.class not compiled");
            try (JarOutputStream out = new JarOutputStream(Files.newOutputStream(output, StandardOpenOption.CREATE_NEW))) {
                int replaced = 0;
                for (Enumeration<JarEntry> e = input.entries(); e.hasMoreElements();) {
                    JarEntry entry = e.nextElement();
                    String n = entry.getName();
                    check(!n.startsWith(HELPER), "input add-on already has " + n);
                    String cls = n.endsWith(".class") ? n.substring(0, n.length() - 6) : null;
                    if (cls != null && patched.containsKey(cls)) {
                        replaced++;
                        continue;
                    }
                    copy(out, entry, read(input, n));
                }
                check(replaced == 2, "expected the 2 PatchSmi classes in the input, found " + replaced);
                for (Map.Entry<String, byte[]> p : patched.entrySet()) write(out, p.getKey() + ".class", p.getValue());
                for (Path p : helpers) write(out, HELPER.substring(0, HELPER.lastIndexOf('/') + 1) + p.getFileName(), Files.readAllBytes(p));
            }
        }
        System.out.println("PASS: LastmodeHandler.restoreLastmode boot screen and audio, focus and session hooks, "
            + "Pcm4acBootAudio added; other add-on entries unchanged");
    }

    static void copy(JarOutputStream out, JarEntry from, byte[] data) throws Exception {
        ZipEntry entry = new ZipEntry(from.getName());
        entry.setTime(from.getTime());
        out.putNextEntry(entry);
        out.write(data);
        out.closeEntry();
    }

    static void write(JarOutputStream out, String name, byte[] data) throws Exception {
        ZipEntry entry = new ZipEntry(name);
        entry.setTime(315532800000L);
        out.putNextEntry(entry);
        out.write(data);
        out.closeEntry();
    }
}
