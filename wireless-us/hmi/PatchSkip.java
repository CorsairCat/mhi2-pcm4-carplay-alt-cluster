import java.io.InputStream;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.Paths;
import java.security.MessageDigest;
import java.util.Enumeration;
import java.util.LinkedHashMap;
import java.util.Map;
import java.util.jar.JarEntry;
import java.util.jar.JarFile;
import java.util.jar.JarOutputStream;
import java.util.zip.ZipEntry;

import org.objectweb.asm.ClassReader;
import org.objectweb.asm.ClassWriter;
import org.objectweb.asm.Opcodes;
import org.objectweb.asm.tree.AbstractInsnNode;
import org.objectweb.asm.tree.ClassNode;
import org.objectweb.asm.tree.FieldInsnNode;
import org.objectweb.asm.tree.InsnList;
import org.objectweb.asm.tree.MethodInsnNode;
import org.objectweb.asm.tree.MethodNode;
import org.objectweb.asm.tree.VarInsnNode;
import org.objectweb.asm.tree.analysis.Analyzer;
import org.objectweb.asm.tree.analysis.BasicVerifier;

/**
 * 0.7.17: cluster skip into CarPlay, CN-family HMI only (MU0815, MU0816,
 * MU0818: their TerminalModeBapCombi is the same bytes, pinned below). On top
 * of the shipped 0.7.16 CN jar, the stock TerminalModeBapCombi.init() gets one
 * static call before its return:
 *   Pcm4acCarplaySkip.register(this.context, this)
 * which registers the cluster skip listener the MU1101 and later HMI registers
 * itself. Pcm4acCarplaySkip is added, Pcm4acSmiProbe is replaced by the rebuilt
 * class (np skip log); every other entry is copied byte for byte.
 *
 * Usage: PatchSkip stock.jar input-addon.jar classes-dir output.jar
 */
public final class PatchSkip implements Opcodes {
    static final String COMBI = "de/audi/app/terminalmode/combi/TerminalModeBapCombi";
    static final String COMBI_SHA = "bb21062ecccdac34a84e96ac52ec996777fd34fda20e4ea1f0b96bb78e846607";
    static final String SKIP = "local/pcm4/Pcm4acCarplaySkip";
    static final String PROBE = "local/pcm4/Pcm4acSmiProbe";
    static final String CONTEXT = "Lde/audi/app/terminalmode/IContext;";

    private static byte[] read(JarFile jar, String name) throws Exception {
        JarEntry entry = jar.getJarEntry(name);
        if (entry == null) throw new IllegalStateException("missing " + name);
        try (InputStream stream = jar.getInputStream(entry)) {
            return stream.readAllBytes();
        }
    }

    private static String sha256(byte[] data) throws Exception {
        StringBuilder digest = new StringBuilder();
        for (byte b : MessageDigest.getInstance("SHA-256").digest(data)) digest.append(String.format("%02x", b & 255));
        return digest.toString();
    }

    static byte[] patchCombi(byte[] stock) throws Exception {
        ClassNode node = new ClassNode();
        new ClassReader(stock).accept(node, 0);
        if (node.version < 46 || node.version > 49) throw new IllegalArgumentException("Unexpected class version " + node.version);
        int hooks = 0;
        for (MethodNode method : node.methods) {
            if (!method.name.equals("init") || !method.desc.equals("()V")) continue;
            int returns = 0;
            for (AbstractInsnNode insn = method.instructions.getFirst(); insn != null; insn = insn.getNext()) {
                if (insn.getOpcode() != RETURN) continue;
                InsnList code = new InsnList();
                code.add(new VarInsnNode(ALOAD, 0));
                code.add(new FieldInsnNode(GETFIELD, COMBI, "context", CONTEXT));
                code.add(new VarInsnNode(ALOAD, 0));
                code.add(new MethodInsnNode(INVOKESTATIC, SKIP, "register", "(" + CONTEXT + "Ljava/lang/Object;)V", false));
                method.instructions.insertBefore(insn, code);
                returns++;
            }
            if (returns != 1) throw new IllegalStateException("init() returns: " + returns);
            new Analyzer<>(new BasicVerifier()).analyze(node.name, method);
            hooks++;
        }
        if (hooks != 1) throw new IllegalStateException("hooks: init " + hooks);
        // As PatchSmi, PatchTel, PatchSrc and PatchNp: hooked stock classes are written as Java 1.4 classes.
        node.version = V1_4;
        ClassWriter writer = new ClassWriter(ClassWriter.COMPUTE_MAXS);
        node.accept(writer);
        return writer.toByteArray();
    }

    public static void main(String[] args) throws Exception {
        Path classes = Paths.get(args[2]);
        Map<String, byte[]> out = new LinkedHashMap<>();
        try (JarFile stock = new JarFile(args[0]); JarFile addon = new JarFile(args[1])) {
            byte[] combi = read(stock, COMBI + ".class");
            if (!sha256(combi).equals(COMBI_SHA)) throw new IllegalStateException("stock " + COMBI + " is " + sha256(combi));
            for (String name : new String[] { COMBI, SKIP })
                if (addon.getJarEntry(name + ".class") != null) throw new IllegalStateException("add-on already has " + name);
            byte[] probe = Files.readAllBytes(classes.resolve(PROBE + ".class"));
            byte[] skip = Files.readAllBytes(classes.resolve(SKIP + ".class"));
            read(addon, PROBE + ".class");   // the input must already carry the probe
            for (Enumeration<JarEntry> e = addon.entries(); e.hasMoreElements();) {
                JarEntry entry = e.nextElement();
                if (entry.getName().startsWith(PROBE + "$")) throw new IllegalStateException("unexpected " + entry.getName());
                out.put(entry.getName(), entry.getName().equals(PROBE + ".class") ? probe : read(addon, entry.getName()));
            }
            out.put(COMBI + ".class", patchCombi(combi));
            out.put(SKIP + ".class", skip);
        }
        try (JarOutputStream jar = new JarOutputStream(Files.newOutputStream(Paths.get(args[3])))) {
            for (Map.Entry<String, byte[]> item : out.entrySet()) {
                ZipEntry entry = new ZipEntry(item.getKey());
                entry.setTime(315532800000L);
                jar.putNextEntry(entry);
                jar.write(item.getValue());
                jar.closeEntry();
            }
        }
        System.out.println("PatchSkip: " + out.size() + " entries, " + COMBI + ".init hooked (1), " + SKIP + " added, "
            + PROBE + " replaced");
    }
}
