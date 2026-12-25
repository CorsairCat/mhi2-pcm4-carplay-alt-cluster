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
import org.objectweb.asm.tree.*;
import org.objectweb.asm.tree.analysis.Analyzer;
import org.objectweb.asm.tree.analysis.BasicVerifier;

/**
 * 0.7.14: on top of a shipped add-on jar (the last released one), the phone
 * application's TelTerminalModeHandler.updateGlobalTelephoneStateProperty
 * first calls Pcm4acSmiProbe.telState (Bluetooth call flag for the wireless
 * hook), and Pcm4acSmiProbe is replaced by the rebuilt class. Every other
 * entry is copied byte for byte. The stock class is byte-identical in every
 * supported firmware (CN, JP, US, EU, P1502, MU1101 jars) and pinned here.
 *
 * Usage: PatchTel stock.jar input-addon.jar probe-classes-dir output.jar
 */
public final class PatchTel implements Opcodes {
    static final String TEL = "de/audi/app/phone/core/terminalmode/TelTerminalModeHandler";
    static final String TEL_SHA = "6fb9e158f0968f89ba4394a81c9fb5b3d8bacff15d6c08c5fab6e4a33a577991";
    static final String STRUCT = "Lde/audi/app/phone/core/state/IGlobalTelephoneStateStruct;";
    static final String HELPER = "local/pcm4/Pcm4acSmiProbe";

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

    static byte[] patch(byte[] stock) throws Exception {
        ClassNode node = new ClassNode();
        new ClassReader(stock).accept(node, 0);
        if (node.version < 46 || node.version > 49) throw new IllegalArgumentException("Unexpected class version " + node.version);
        int hooked = 0;
        for (MethodNode method : node.methods) {
            if (!method.name.equals("updateGlobalTelephoneStateProperty") || !method.desc.equals("(I" + STRUCT + ")V")) continue;
            InsnList code = new InsnList();
            code.add(new VarInsnNode(ALOAD, 2));
            code.add(new MethodInsnNode(INVOKESTATIC, HELPER, "telState", "(" + STRUCT + ")V", false));
            method.instructions.insert(code);
            new Analyzer<>(new BasicVerifier()).analyze(node.name, method);
            hooked++;
        }
        if (hooked != 1) throw new IllegalStateException("updateGlobalTelephoneStateProperty hooks: " + hooked);
        // As PatchSmi: hooked stock classes are written as Java 1.4 classes.
        node.version = V1_4;
        ClassWriter writer = new ClassWriter(ClassWriter.COMPUTE_MAXS);
        node.accept(writer);
        return writer.toByteArray();
    }

    public static void main(String[] args) throws Exception {
        Path classes = Paths.get(args[2]);
        Map<String, byte[]> out = new LinkedHashMap<>();
        try (JarFile stock = new JarFile(args[0]); JarFile addon = new JarFile(args[1])) {
            byte[] tel = read(stock, TEL + ".class");
            if (!sha256(tel).equals(TEL_SHA)) throw new IllegalStateException("stock " + TEL + " is " + sha256(tel));
            if (addon.getJarEntry(TEL + ".class") != null) throw new IllegalStateException("add-on already has " + TEL);
            byte[] probe = Files.readAllBytes(classes.resolve(HELPER + ".class"));
            read(addon, HELPER + ".class");   // the input must already carry the probe
            for (Enumeration<JarEntry> e = addon.entries(); e.hasMoreElements();) {
                JarEntry entry = e.nextElement();
                if (entry.getName().startsWith(HELPER + "$")) throw new IllegalStateException("unexpected " + entry.getName());
                out.put(entry.getName(), entry.getName().equals(HELPER + ".class") ? probe : read(addon, entry.getName()));
            }
            out.put(TEL + ".class", patch(tel));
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
        System.out.println("PatchTel: " + out.size() + " entries, " + TEL + " hooked, " + HELPER + " replaced");
    }
}
