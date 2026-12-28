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
import org.objectweb.asm.tree.IntInsnNode;
import org.objectweb.asm.tree.MethodInsnNode;
import org.objectweb.asm.tree.MethodNode;
import org.objectweb.asm.tree.TypeInsnNode;
import org.objectweb.asm.tree.VarInsnNode;
import org.objectweb.asm.tree.analysis.Analyzer;
import org.objectweb.asm.tree.analysis.BasicVerifier;

/**
 * 0.7.21: the cluster skip tracker, CN-family HMI only (MU0815, MU0816, MU0818:
 * their ServiceManagerAudio is the same bytes, pinned below).
 *
 * The 0.7.17 cluster skip (PatchSkip) registers a
 * CombiBAPServiceTerminalModeListener, but the CN-family
 * ServiceManagerAudio.trackServices() opens its ServiceTracker on six names
 * without it (MU1476 lists it as the fifth), so the listener never reached the
 * cluster's TerminalMode connector and a cluster skip went nowhere (MU0815 car
 * log: "np skip registered", no "np skip count="). The stock addingService
 * already hands a TerminalMode listener to the connector.
 *
 * trackServices() builds its String[] and stores it (astore_1) before creating
 * the tracker. One static call goes in front of that store:
 *   names = Pcm4acCarplaySkip.track(names)
 * which appends the listener name (and returns the list unchanged on any
 * error). Pcm4acCarplaySkip is replaced by the rebuilt class; every other entry
 * is copied byte for byte.
 *
 * Usage: PatchSkipTrack stock.jar input-addon.jar classes-dir output.jar
 */
public final class PatchSkipTrack implements Opcodes {
    static final String AUDIO = "de/audi/app/combi/bap/app/audio/ServiceManagerAudio";
    static final String AUDIO_SHA = "18ccd7f3d03baee0705b8c080e8a3dbbd0adbbae586a3477370aea4aa81d2ff8";
    static final String SKIP = "local/pcm4/Pcm4acCarplaySkip";
    static final String COMBI = "de/audi/app/terminalmode/combi/TerminalModeBapCombi";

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

    static byte[] patchAudio(byte[] stock) throws Exception {
        ClassNode node = new ClassNode();
        new ClassReader(stock).accept(node, 0);
        if (node.version < 46 || node.version > 49) throw new IllegalArgumentException("Unexpected class version " + node.version);
        int hooks = 0;
        for (MethodNode method : node.methods) {
            if (!method.name.equals("trackServices") || !method.desc.equals("()V")) continue;
            AbstractInsnNode first = method.instructions.getFirst();
            while (first != null && first.getOpcode() < 0) first = first.getNext();
            AbstractInsnNode array = first == null ? null : first.getNext();
            if (first == null || first.getOpcode() != BIPUSH || ((IntInsnNode) first).operand != 6
                    || array == null || array.getOpcode() != ANEWARRAY || !((TypeInsnNode) array).desc.equals("java/lang/String"))
                throw new IllegalStateException("trackServices does not start with new String[6]");
            int stores = 0;
            AbstractInsnNode store = null;
            for (AbstractInsnNode insn = array.getNext(); insn != null; insn = insn.getNext()) {
                if (insn.getOpcode() == AASTORE) stores++;
                if (insn.getOpcode() == ASTORE) {
                    store = insn;
                    break;
                }
            }
            if (stores != 6 || store == null || ((VarInsnNode) store).var != 1)
                throw new IllegalStateException("trackServices: " + stores + " names before the store");
            method.instructions.insertBefore(store,
                new MethodInsnNode(INVOKESTATIC, SKIP, "track", "([Ljava/lang/String;)[Ljava/lang/String;", false));
            new Analyzer<>(new BasicVerifier()).analyze(node.name, method);
            hooks++;
        }
        if (hooks != 1) throw new IllegalStateException("hooks: trackServices " + hooks);
        // As the other patchers: hooked stock classes are written as Java 1.4 classes.
        node.version = V1_4;
        ClassWriter writer = new ClassWriter(ClassWriter.COMPUTE_MAXS);
        node.accept(writer);
        return writer.toByteArray();
    }

    public static void main(String[] args) throws Exception {
        Path classes = Paths.get(args[2]);
        Map<String, byte[]> out = new LinkedHashMap<>();
        try (JarFile stock = new JarFile(args[0]); JarFile addon = new JarFile(args[1])) {
            byte[] audio = read(stock, AUDIO + ".class");
            if (!sha256(audio).equals(AUDIO_SHA)) throw new IllegalStateException("stock " + AUDIO + " is " + sha256(audio));
            if (addon.getJarEntry(AUDIO + ".class") != null) throw new IllegalStateException("add-on already has " + AUDIO);
            read(addon, SKIP + ".class");    // the input must carry the 0.7.17 cluster skip
            read(addon, COMBI + ".class");
            byte[] skip = Files.readAllBytes(classes.resolve(SKIP + ".class"));
            for (Enumeration<JarEntry> e = addon.entries(); e.hasMoreElements();) {
                JarEntry entry = e.nextElement();
                if (entry.getName().startsWith(SKIP + "$")) throw new IllegalStateException("unexpected " + entry.getName());
                out.put(entry.getName(), entry.getName().equals(SKIP + ".class") ? skip : read(addon, entry.getName()));
            }
            out.put(AUDIO + ".class", patchAudio(audio));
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
        System.out.println("PatchSkipTrack: " + out.size() + " entries, " + AUDIO + ".trackServices hooked (1), "
            + SKIP + " replaced");
    }
}
