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
import org.objectweb.asm.tree.JumpInsnNode;
import org.objectweb.asm.tree.LabelNode;
import org.objectweb.asm.tree.MethodInsnNode;
import org.objectweb.asm.tree.MethodNode;
import org.objectweb.asm.tree.VarInsnNode;
import org.objectweb.asm.tree.analysis.Analyzer;
import org.objectweb.asm.tree.analysis.BasicVerifier;

/**
 * 0.7.19: the cluster's CarPlay source for a wireless session (every profile;
 * the stock class is the same bytes in the MU0815 and MU1476 code families).
 *
 * The stock TerminalModeBapCombi$ActiveDeviceStateListener.updateActiveDeviceState
 * starts with
 *   if (device.connectionState().is(ACTIVATING)) { ...source 37 to the cluster... }
 * and a wireless session never reaches it with ACTIVATING (Pcm4acClusterSource).
 * The patched method starts with
 *   if (Pcm4acClusterSource.activation(device)) goto <the stock block>;
 * and is otherwise unchanged. Pcm4acClusterSource is added, Pcm4acSmiProbe is
 * replaced by the rebuilt class (np activation log); every other entry is
 * copied byte for byte.
 *
 * Usage: PatchActivating stock.jar input-addon.jar classes-dir output.jar
 */
public final class PatchActivating implements Opcodes {
    static final String LISTENER = "de/audi/app/terminalmode/combi/TerminalModeBapCombi$ActiveDeviceStateListener";
    static final String LISTENER_SHA = "1edeab430a55b3f94e301e276f2fa19370cc6a10eec62d6a8f3e8a719fd8aaf1";
    static final String HELPER = "local/pcm4/Pcm4acClusterSource";
    static final String PROBE = "local/pcm4/Pcm4acSmiProbe";
    static final String DEVICE = "de/audi/app/terminalmode/device/TMDevice";
    static final String STATE = DEVICE + "$ConnectionState";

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

    private static AbstractInsnNode real(AbstractInsnNode n) {
        while (n != null && n.getOpcode() < 0) n = n.getNext();
        return n;
    }

    static byte[] patchListener(byte[] stock) throws Exception {
        ClassNode node = new ClassNode();
        new ClassReader(stock).accept(node, 0);
        if (node.version < 46 || node.version > 49) throw new IllegalArgumentException("Unexpected class version " + node.version);
        int hooks = 0;
        for (MethodNode method : node.methods) {
            if (!method.name.equals("updateActiveDeviceState") || !method.desc.equals("(L" + DEVICE + ";)V")) continue;
            // The stock start: aload 1, connectionState(), getstatic ACTIVATING, is(), ifeq <past the block>.
            AbstractInsnNode a = real(method.instructions.getFirst());
            AbstractInsnNode b = real(a.getNext());
            AbstractInsnNode c = real(b.getNext());
            AbstractInsnNode d = real(c.getNext());
            AbstractInsnNode e = real(d.getNext());
            boolean shape = a.getOpcode() == ALOAD && ((VarInsnNode) a).var == 1
                && b instanceof MethodInsnNode && ((MethodInsnNode) b).owner.equals(DEVICE) && ((MethodInsnNode) b).name.equals("connectionState")
                && c instanceof FieldInsnNode && c.getOpcode() == GETSTATIC && ((FieldInsnNode) c).owner.equals(STATE)
                    && ((FieldInsnNode) c).name.equals("ACTIVATING")
                && d instanceof MethodInsnNode && ((MethodInsnNode) d).owner.equals(STATE) && ((MethodInsnNode) d).name.equals("is")
                && e.getOpcode() == IFEQ;
            if (!shape) throw new IllegalStateException("unexpected start of updateActiveDeviceState");
            LabelNode block = new LabelNode();
            method.instructions.insert(e, block);   // first instruction of the stock ACTIVATING block
            InsnList code = new InsnList();
            code.add(new VarInsnNode(ALOAD, 1));
            code.add(new MethodInsnNode(INVOKESTATIC, HELPER, "activation", "(L" + DEVICE + ";)Z", false));
            code.add(new JumpInsnNode(IFNE, block));
            method.instructions.insertBefore(a, code);
            new Analyzer<>(new BasicVerifier()).analyze(node.name, method);
            hooks++;
        }
        if (hooks != 1) throw new IllegalStateException("hooks: updateActiveDeviceState " + hooks);
        // As PatchSmi, PatchTel, PatchSrc, PatchNp and PatchSkip: hooked stock classes are written as Java 1.4 classes.
        node.version = V1_4;
        ClassWriter writer = new ClassWriter(ClassWriter.COMPUTE_MAXS);
        node.accept(writer);
        return writer.toByteArray();
    }

    public static void main(String[] args) throws Exception {
        Path classes = Paths.get(args[2]);
        Map<String, byte[]> out = new LinkedHashMap<>();
        try (JarFile stock = new JarFile(args[0]); JarFile addon = new JarFile(args[1])) {
            byte[] listener = read(stock, LISTENER + ".class");
            if (!sha256(listener).equals(LISTENER_SHA)) throw new IllegalStateException("stock " + LISTENER + " is " + sha256(listener));
            for (String name : new String[] { LISTENER, HELPER })
                if (addon.getJarEntry(name + ".class") != null) throw new IllegalStateException("add-on already has " + name);
            byte[] probe = Files.readAllBytes(classes.resolve(PROBE + ".class"));
            byte[] helper = Files.readAllBytes(classes.resolve(HELPER + ".class"));
            read(addon, PROBE + ".class");   // the input must already carry the probe
            for (Enumeration<JarEntry> en = addon.entries(); en.hasMoreElements();) {
                JarEntry entry = en.nextElement();
                if (entry.getName().startsWith(PROBE + "$") || entry.getName().startsWith(HELPER + "$"))
                    throw new IllegalStateException("unexpected " + entry.getName());
                out.put(entry.getName(), entry.getName().equals(PROBE + ".class") ? probe : read(addon, entry.getName()));
            }
            out.put(LISTENER + ".class", patchListener(listener));
            out.put(HELPER + ".class", helper);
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
        System.out.println("PatchActivating: " + out.size() + " entries, " + LISTENER + ".updateActiveDeviceState hooked (1), "
            + HELPER + " added, " + PROBE + " replaced");
    }
}
