import java.io.InputStream;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.Paths;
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
 * 0.8.5: on top of a shipped add-on jar (the last released one), three stock
 * CarPlay-app classes call Pcm4acNaviGuard (built-in route guidance while
 * CarPlay owns navigation, "CarPlay before navigation" start-up order only):
 *
 *   StateHandlerImpl.<init>          at every return: handler(this)
 *   NaviAppHandler.updateRgActive(Z)  first: routeGuidance(this, active)
 *   NaviAppHandler$1.addingService    at every return: serviceAdded(outer, result)
 *
 * The stock code runs unchanged after each call. Pcm4acNaviGuard and its inner
 * classes are added from the classes directory; every other entry is copied
 * byte for byte. NaviAppHandler and NaviAppHandler$1 are byte-identical in all
 * nine supported firmwares; StateHandlerImpl has one CN-family build
 * (MU0815/0816/0818) and one for the others. All are pinned here.
 *
 * Usage: PatchNavi stock.jar input-addon.jar guard-classes-dir output.jar
 */
public final class PatchNavi implements Opcodes {
    static final String NAVI = "de/audi/app/terminalmode/NaviAppHandler";
    static final String NAVI_SHA = "ee33adf80ccdb74c4b1a89388d3975b1b5623c8ae19a2fc2f32c1bd82510887b";
    static final String ADDING = NAVI + "$1";
    static final String ADDING_SHA = "0b0d52fa5bc4e77f3366082aa488aaa4115554d5249b5b2f874e759081dd787b";
    static final String STATE = "de/audi/app/terminalmode/statemachine/StateHandlerImpl";
    static final String[] STATE_SHA = {
        "608c9d90df44f3d7588b2a527b6b510f47fcb292357dc72a07f95a5945dd9718",   // MU0815, MU0816, MU0818
        "94684a1084df301068ce14cbc40683e3c31e608682f097d5785a0166027b85ae",   // the others
    };
    static final String GUARD = "local/pcm4/Pcm4acNaviGuard";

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

    private static ClassNode node(byte[] data) {
        ClassNode node = new ClassNode();
        new ClassReader(data).accept(node, 0);
        if (node.version < 46 || node.version > 49) throw new IllegalArgumentException("Unexpected class version " + node.version);
        return node;
    }

    private static byte[] write(ClassNode node) {
        // As PatchSmi: hooked stock classes are written as Java 1.4 classes.
        node.version = V1_4;
        ClassWriter writer = new ClassWriter(ClassWriter.COMPUTE_MAXS);
        node.accept(writer);
        return writer.toByteArray();
    }

    private static List<AbstractInsnNode> returns(MethodNode method, int opcode) {
        List<AbstractInsnNode> found = new ArrayList<>();
        for (AbstractInsnNode insn = method.instructions.getFirst(); insn != null; insn = insn.getNext()) {
            if (insn.getOpcode() == opcode) found.add(insn);
        }
        return found;
    }

    static byte[] patchState(byte[] stock) throws Exception {
        ClassNode node = node(stock);
        int hooked = 0;
        for (MethodNode method : node.methods) {
            if (!method.name.equals("<init>")) continue;
            for (AbstractInsnNode ret : returns(method, RETURN)) {
                InsnList code = new InsnList();
                code.add(new VarInsnNode(ALOAD, 0));
                code.add(new MethodInsnNode(INVOKESTATIC, GUARD, "handler", "(Ljava/lang/Object;)V", false));
                method.instructions.insertBefore(ret, code);
                hooked++;
            }
            new Analyzer<>(new BasicVerifier()).analyze(node.name, method);
        }
        if (hooked < 1) throw new IllegalStateException("StateHandlerImpl constructor hooks: " + hooked);
        return write(node);
    }

    static byte[] patchNavi(byte[] stock) throws Exception {
        ClassNode node = node(stock);
        int hooked = 0;
        for (MethodNode method : node.methods) {
            if (!method.name.equals("updateRgActive") || !method.desc.equals("(Z)V")) continue;
            InsnList code = new InsnList();
            code.add(new VarInsnNode(ALOAD, 0));
            code.add(new VarInsnNode(ILOAD, 1));
            code.add(new MethodInsnNode(INVOKESTATIC, GUARD, "routeGuidance", "(L" + NAVI + ";Z)V", false));
            method.instructions.insert(code);
            new Analyzer<>(new BasicVerifier()).analyze(node.name, method);
            hooked++;
        }
        if (hooked != 1) throw new IllegalStateException("updateRgActive hooks: " + hooked);
        return write(node);
    }

    static byte[] patchAdding(byte[] stock) throws Exception {
        ClassNode node = node(stock);
        String outer = null;
        for (FieldNode field : node.fields) {
            if (field.desc.equals("L" + NAVI + ";")) {
                if (outer != null) throw new IllegalStateException("two outer fields in " + ADDING);
                outer = field.name;
            }
        }
        if (outer == null) throw new IllegalStateException("no outer field in " + ADDING);
        int hooked = 0;
        for (MethodNode method : node.methods) {
            if (!method.name.equals("addingService")
                    || !method.desc.equals("(Lorg/osgi/framework/ServiceReference;)Ljava/lang/Object;")) continue;
            for (AbstractInsnNode ret : returns(method, ARETURN)) {
                InsnList code = new InsnList();
                code.add(new InsnNode(DUP));
                code.add(new VarInsnNode(ALOAD, 0));
                code.add(new FieldInsnNode(GETFIELD, ADDING, outer, "L" + NAVI + ";"));
                code.add(new InsnNode(SWAP));
                code.add(new MethodInsnNode(INVOKESTATIC, GUARD, "serviceAdded", "(L" + NAVI + ";Ljava/lang/Object;)V", false));
                method.instructions.insertBefore(ret, code);
                hooked++;
            }
            new Analyzer<>(new BasicVerifier()).analyze(node.name, method);
        }
        if (hooked < 1) throw new IllegalStateException("addingService hooks: " + hooked);
        return write(node);
    }

    public static void main(String[] args) throws Exception {
        Path classes = Paths.get(args[2]);
        Map<String, byte[]> out = new LinkedHashMap<>();
        try (JarFile stock = new JarFile(args[0]); JarFile addon = new JarFile(args[1])) {
            byte[] navi = read(stock, NAVI + ".class");
            byte[] adding = read(stock, ADDING + ".class");
            byte[] state = read(stock, STATE + ".class");
            if (!sha256(navi).equals(NAVI_SHA)) throw new IllegalStateException("stock " + NAVI + " is " + sha256(navi));
            if (!sha256(adding).equals(ADDING_SHA)) throw new IllegalStateException("stock " + ADDING + " is " + sha256(adding));
            String stateSha = sha256(state);
            if (!stateSha.equals(STATE_SHA[0]) && !stateSha.equals(STATE_SHA[1])) {
                throw new IllegalStateException("stock " + STATE + " is " + stateSha);
            }
            for (String name : new String[] { NAVI, ADDING, STATE, GUARD }) {
                if (addon.getJarEntry(name + ".class") != null) throw new IllegalStateException("add-on already has " + name);
            }
            for (Enumeration<JarEntry> e = addon.entries(); e.hasMoreElements();) {
                JarEntry entry = e.nextElement();
                if (entry.getName().startsWith(GUARD + "$")) throw new IllegalStateException("unexpected " + entry.getName());
                out.put(entry.getName(), read(addon, entry.getName()));
            }
            Path dir = classes.resolve("local/pcm4");
            List<String> guard = new ArrayList<>();
            try (java.util.stream.Stream<Path> list = Files.list(dir)) {
                list.map(p -> p.getFileName().toString())
                    .filter(n -> n.equals("Pcm4acNaviGuard.class") || (n.startsWith("Pcm4acNaviGuard$") && n.endsWith(".class")))
                    .sorted().forEach(guard::add);
            }
            if (!guard.contains("Pcm4acNaviGuard.class")) throw new IllegalStateException("no Pcm4acNaviGuard.class in " + dir);
            for (String name : guard) out.put("local/pcm4/" + name, Files.readAllBytes(dir.resolve(name)));
            out.put(STATE + ".class", patchState(state));
            out.put(NAVI + ".class", patchNavi(navi));
            out.put(ADDING + ".class", patchAdding(adding));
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
        System.out.println("PatchNavi: " + out.size() + " entries, " + NAVI + ", " + ADDING + " and " + STATE + " hooked");
    }
}
