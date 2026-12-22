import java.io.InputStream;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.Paths;
import java.security.MessageDigest;
import java.util.Enumeration;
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

public final class PatchBluetooth implements Opcodes {
    private static final String LISTENER = "de/audi/app/bluetooth/core/BluetoothDSIListener";
    private static final String HELPER = "local/pcm4/Pcm4acBluetoothProbe";
    private static final String DESCRIPTOR = "([Lorg/dsi/ifc/bluetooth/TrustedDevice;I)V";
    private static final String STOCK = "e18a81a8e239be744261f17842bf50994fb4e3e55aa998469f63cd970f32f258";

    private static byte[] read(JarFile jar, JarEntry entry) throws Exception {
        try (InputStream stream = jar.getInputStream(entry)) {
            java.io.ByteArrayOutputStream data = new java.io.ByteArrayOutputStream();
            byte[] buffer = new byte[8192];
            for (int size; (size = stream.read(buffer)) != -1;) data.write(buffer, 0, size);
            return data.toByteArray();
        }
    }

    private static void write(JarOutputStream jar, String name, byte[] data) throws Exception {
        ZipEntry entry = new ZipEntry(name);
        entry.setTime(315532800000L);
        jar.putNextEntry(entry);
        jar.write(data);
        jar.closeEntry();
    }

    public static void main(String[] args) throws Exception {
        Path output = Paths.get(args[3]);
        byte[] input;
        try (JarFile stock = new JarFile(args[0])) {
            input = read(stock, stock.getJarEntry(LISTENER + ".class"));
        }
        StringBuilder digest = new StringBuilder();
        for (byte b : MessageDigest.getInstance("SHA-256").digest(input)) {
            digest.append(String.format("%02x", b & 255));
        }
        if (!STOCK.contentEquals(digest)) throw new IllegalArgumentException("Unexpected CN Bluetooth DSI listener");
        ClassNode node = new ClassNode();
        new ClassReader(input).accept(node, 0);
        MethodNode target = null;
        for (MethodNode method : node.methods) {
            if (method.name.equals("updateTrustedDevices") && method.desc.equals(DESCRIPTOR)) {
                if (target != null) throw new IllegalArgumentException("Duplicate trusted-device callback");
                target = method;
            }
        }
        if (target == null) throw new IllegalArgumentException("Missing trusted-device callback");
        InsnList hook = new InsnList();
        hook.add(new VarInsnNode(ALOAD, 1));
        hook.add(new VarInsnNode(ILOAD, 2));
        hook.add(new MethodInsnNode(INVOKESTATIC, HELPER, "trustedDevices", DESCRIPTOR, false));
        target.instructions.insert(hook);
        target.maxStack = Math.max(target.maxStack, 2);
        new Analyzer<>(new BasicVerifier()).analyze(node.name, target);
        ClassWriter writer = new ClassWriter(ClassWriter.COMPUTE_MAXS);
        node.accept(writer);
        try (JarFile addon = new JarFile(args[1]);
                JarOutputStream result = new JarOutputStream(
                    Files.newOutputStream(output, java.nio.file.StandardOpenOption.CREATE_NEW))) {
            for (Enumeration<JarEntry> entries = addon.entries(); entries.hasMoreElements();) {
                JarEntry entry = entries.nextElement();
                if (entry.getName().equals(LISTENER + ".class") || entry.getName().startsWith(HELPER)) {
                    throw new IllegalArgumentException("Bluetooth callback already installed in input add-on");
                }
                write(result, entry.getName(), read(addon, entry));
            }
            write(result, LISTENER + ".class", writer.toByteArray());
            for (String name : new String[] { HELPER, HELPER + "$Event", HELPER + "$Later" }) {  // 0.6.13 Later
                write(result, name + ".class", Files.readAllBytes(Paths.get(args[2], name + ".class")));
            }
        }
    }
}
