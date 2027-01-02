import java.io.InputStream;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.Paths;
import java.nio.file.StandardOpenOption;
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
import org.objectweb.asm.MethodVisitor;
import org.objectweb.asm.Opcodes;
import org.objectweb.asm.Type;
import org.objectweb.asm.tree.*;
import org.objectweb.asm.tree.analysis.Analyzer;
import org.objectweb.asm.tree.analysis.BasicVerifier;

/**
 * A18 vehicle data for the CN add-on.
 *
 *   adapters STOCK.jar CLASSES   write local/pcm4/Cn*Adapter: no-op implementations of the
 *                                three stock DSI listener interfaces, Java 1.4 class files
 *   patch STOCK.jar IN.jar CLASSES OUT.jar
 *                                IN.jar (the A17 add-on) plus the helper classes and a
 *                                ServiceManagerImpl whose constructor ends with
 *                                Pcm4acVehicleData.start(this)
 */
public final class PatchVehicle implements Opcodes {
    static final String SERVICE_MANAGER = "de/audi/app/terminalmode/osgi/ServiceManagerImpl";
    static final String SERVICE_MANAGER_SHA = "562e484882339ef80b12bd157101b52fdc8cbf3220702d9ba91066e5b0278bdc";
    static final String HELPER = "local/pcm4/Pcm4acVehicleData";
    static final String[][] ADAPTERS = {
        { "local/pcm4/Pcm4acKombiAdapter", "org/dsi/ifc/carkombi/DSICarKombiListener" },
        { "local/pcm4/Pcm4acGeneralAdapter", "org/dsi/ifc/generalvehiclestates/DSIGeneralVehicleStatesListener" },
        { "local/pcm4/Pcm4acVehicleStatesAdapter", "org/dsi/ifc/carvehiclestates/DSICarVehicleStatesListener" },
        { "local/pcm4/Pcm4acBluetoothAdapter", "org/dsi/ifc/bluetooth/DSIBluetoothListener" },
        { "local/pcm4/Pcm4acSoundAdapter", "org/dsi/ifc/audio/DSISoundListener" },
    };
    static final String[] HELPERS = {
        HELPER, HELPER + "$Kombi", HELPER + "$General", HELPER + "$Dynamic", HELPER + "$Bluetooth", HELPER + "$Sound",
        ADAPTERS[0][0], ADAPTERS[1][0], ADAPTERS[2][0], ADAPTERS[3][0], ADAPTERS[4][0],
        "local/pcm4/Pcm4acVehicleMotion", "local/pcm4/Pcm4acVehicleMotion$Fit",     // A21 motion
    };

    static byte[] read(JarFile jar, String name) throws Exception {
        JarEntry entry = jar.getJarEntry(name);
        if (entry == null) throw new IllegalArgumentException("Missing " + name);
        try (InputStream stream = jar.getInputStream(entry)) {
            return stream.readAllBytes();
        }
    }

    static void write(JarOutputStream jar, String name, byte[] data) throws Exception {
        ZipEntry entry = new ZipEntry(name);
        entry.setTime(315532800000L);
        jar.putNextEntry(entry);
        jar.write(data);
        jar.closeEntry();
    }

    static String sha256(byte[] data) throws Exception {
        StringBuilder out = new StringBuilder();
        for (byte b : MessageDigest.getInstance("SHA-256").digest(data)) out.append(String.format("%02x", b & 255));
        return out.toString();
    }

    /** All abstract methods of an interface and its super-interfaces, by name + descriptor. */
    static void collect(JarFile stock, String iface, Map<String, MethodNode> out) throws Exception {
        ClassNode node = new ClassNode();
        new ClassReader(read(stock, iface + ".class")).accept(node, 0);
        if ((node.access & ACC_INTERFACE) == 0) throw new IllegalArgumentException(iface + " is not an interface");
        for (MethodNode m : node.methods) {
            if ((m.access & ACC_ABSTRACT) != 0) out.putIfAbsent(m.name + m.desc, m);
        }
        for (String parent : node.interfaces) collect(stock, parent, out);
    }

    static byte[] adapter(JarFile stock, String name, String iface) throws Exception {
        Map<String, MethodNode> methods = new LinkedHashMap<>();
        collect(stock, iface, methods);
        ClassWriter cw = new ClassWriter(ClassWriter.COMPUTE_MAXS);
        cw.visit(V1_4, ACC_PUBLIC | ACC_SUPER | ACC_ABSTRACT, name, null, "java/lang/Object", new String[] { iface });
        MethodVisitor init = cw.visitMethod(ACC_PUBLIC, "<init>", "()V", null, null);
        init.visitCode();
        init.visitVarInsn(ALOAD, 0);
        init.visitMethodInsn(INVOKESPECIAL, "java/lang/Object", "<init>", "()V", false);
        init.visitInsn(RETURN);
        init.visitMaxs(0, 0);
        init.visitEnd();
        for (MethodNode m : methods.values()) {
            MethodVisitor mv = cw.visitMethod(ACC_PUBLIC, m.name, m.desc, null, null);
            mv.visitCode();
            Type ret = Type.getReturnType(m.desc);
            switch (ret.getSort()) {
                case Type.VOID: mv.visitInsn(RETURN); break;
                case Type.LONG: mv.visitInsn(LCONST_0); mv.visitInsn(LRETURN); break;
                case Type.FLOAT: mv.visitInsn(FCONST_0); mv.visitInsn(FRETURN); break;
                case Type.DOUBLE: mv.visitInsn(DCONST_0); mv.visitInsn(DRETURN); break;
                case Type.OBJECT: case Type.ARRAY: mv.visitInsn(ACONST_NULL); mv.visitInsn(ARETURN); break;
                default: mv.visitInsn(ICONST_0); mv.visitInsn(IRETURN); break;
            }
            mv.visitMaxs(0, 0);
            mv.visitEnd();
        }
        cw.visitEnd();
        System.out.println(name + ": " + methods.size() + " methods of " + iface);
        return cw.toByteArray();
    }

    static byte[] patchServiceManager(byte[] input) throws Exception {
        String digest = sha256(input);
        if (!SERVICE_MANAGER_SHA.equals(digest)) throw new IllegalArgumentException("Unexpected CN ServiceManagerImpl " + digest);
        ClassNode node = new ClassNode();
        new ClassReader(input).accept(node, 0);
        if (node.version != 49) throw new IllegalArgumentException("Unexpected ServiceManagerImpl class version");
        int constructors = 0;
        for (MethodNode m : node.methods) {
            if (!m.name.equals("<init>")) continue;
            constructors++;
            int returns = 0;
            for (AbstractInsnNode insn = m.instructions.getFirst(); insn != null; insn = insn.getNext()) {
                if (insn.getOpcode() != RETURN) continue;
                InsnList hook = new InsnList();
                hook.add(new VarInsnNode(ALOAD, 0));
                hook.add(new MethodInsnNode(INVOKESTATIC, HELPER, "start",
                    "(Lde/audi/app/terminalmode/osgi/IServiceManager;)V", false));
                m.instructions.insertBefore(insn, hook);
                returns++;
            }
            if (returns == 0) throw new IllegalArgumentException("Constructor without return");
            m.maxStack = Math.max(m.maxStack, 1);
            new Analyzer<>(new BasicVerifier()).analyze(node.name, m);
        }
        if (constructors != 1) throw new IllegalArgumentException("Expected one ServiceManagerImpl constructor");
        node.version = V1_4;
        ClassWriter writer = new ClassWriter(ClassWriter.COMPUTE_MAXS);
        node.accept(writer);
        return writer.toByteArray();
    }

    public static void main(String[] args) throws Exception {
        if (args.length == 3 && args[0].equals("adapters")) {
            try (JarFile stock = new JarFile(args[1])) {
                for (String[] a : ADAPTERS) {
                    Path out = Paths.get(args[2], a[0] + ".class");
                    Files.createDirectories(out.getParent());
                    Files.write(out, adapter(stock, a[0], a[1]));
                }
            }
            return;
        }
        if (args.length != 5 || !args[0].equals("patch")) {
            throw new IllegalArgumentException("usage: adapters STOCK CLASSES | patch STOCK IN CLASSES OUT");
        }
        byte[] manager;
        try (JarFile stock = new JarFile(args[1])) {
            manager = patchServiceManager(read(stock, SERVICE_MANAGER + ".class"));
        }
        try (JarFile addon = new JarFile(args[2]);
                JarOutputStream result = new JarOutputStream(
                    Files.newOutputStream(Paths.get(args[4]), StandardOpenOption.CREATE_NEW))) {
            for (Enumeration<JarEntry> entries = addon.entries(); entries.hasMoreElements();) {
                JarEntry entry = entries.nextElement();
                String name = entry.getName();
                if (name.equals(SERVICE_MANAGER + ".class") || name.startsWith("local/pcm4/Pcm4acVehicle")
                        || name.endsWith("Adapter.class") && name.startsWith("local/pcm4/Cn")) {
                    throw new IllegalArgumentException("Vehicle data already installed in input add-on: " + name);
                }
                write(result, name, read(addon, name));
            }
            write(result, SERVICE_MANAGER + ".class", manager);
            for (String name : HELPERS) {
                byte[] data = Files.readAllBytes(Paths.get(args[3], name + ".class"));
                if (data[7] != 48) throw new IllegalArgumentException(name + " is not a Java 1.4 class");
                write(result, name + ".class", data);
            }
        }
    }
}
