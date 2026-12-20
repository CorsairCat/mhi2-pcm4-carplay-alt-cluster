import java.io.InputStream;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.Paths;
import java.nio.file.StandardOpenOption;
import java.security.MessageDigest;
import java.util.ArrayList;
import java.util.Enumeration;
import java.util.List;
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
 * A21 r3 cluster map zoom for the region add-on (docs/REGION_PORTING.md).
 *
 *   bridge IN.jar CLASSES
 *       ProjectionBridge of IN.jar (pinned) plus
 *       public static boolean pcm4ClusterOwned(), written to CLASSES so that
 *       ClusterZoom can be compiled against it
 *   patch REGION STOCK.jar IN.jar CLASSES OUT.jar
 *       IN.jar plus that ProjectionBridge, local/pcm4/ClusterZoom from CLASSES
 *       and the region's stock CombiBAPListener (pinned by sha256) whose
 *       setMapScale(int) first asks ClusterZoom.scale(...):
 *
 *         if (ClusterZoom.scale(steps, autoZoomSetting, autoZoomActive,
 *                               mapScale == null ? -1 : mapScale.getValue())) {
 *             updateMapScale();   // the stock MapScale_Status reply, scale unchanged
 *             return;
 *         }
 *         ...stock body unchanged...
 *
 * The stock method body is compared instruction by instruction (opcodes, the
 * fields and methods it uses, constants) before it is patched; the class file
 * goes from major 46 to 48 (Java 1.4, no stack map frames).
 */
public final class PatchClusterZoom implements Opcodes {
    static final String COMBI = "de/audi/tghu/navi/app/cluster/CombiBAPListener";
    static final String DISTANCE = "de/audi/tghu/navi/app/cluster/BAPDistanceFormatter$BAPDistance";
    static final String BRIDGE = "local/pcm4/ProjectionBridge";
    static final String HELPER = "local/pcm4/ClusterZoom";
    /* ProjectionBridge is the same class in every region's wired v0.4.2 add-on. */
    static final String BRIDGE_SHA = "ee42bb42568de891a52f37a95f141c50d6e3f89561e0eff6870c060a10ff8d5c";
    /* The stock CombiBAPListener of each region's lsd.jxe (stock.jar of build-region-hmi.sh). */
    static final String[][] COMBI_SHA = {
        { "cn", "2573356e6925a5403fef6503458612b3637f36a1201156c48326553af488b4a1" },
        { "us", "4a74fb1bcfb153a493fd0088c0e0c77bb04cea563bf7ff5cac13aadc802c90ee" },
    };
    /* setMapScale(I)V of both regions (javap; identical apart from constant-pool indexes). */
    static final String[] STOCK_BODY = {
        "ALOAD 0", "GETFIELD " + COMBI + ".logChannel", "LDC 10000000", "LDC CombiBAPListener#setMapScale() - steps: %1",
        "ILOAD 1", "I2L", "INVOKEVIRTUAL de/audi/atip/log/LogChannel.log(ILjava/lang/String;J)Z", "POP",
        "ALOAD 0", "GETFIELD " + COMBI + ".mapManager",
        "INVOKEVIRTUAL de/audi/tghu/navi/app/map/MapManager.getMapKombi()Lde/audi/tghu/navi/app/map/AbstractMap;",
        "ASTORE 2", "ALOAD 2", "IFNULL", "ILOAD 1", "IFEQ", "ALOAD 2",
        "INVOKEVIRTUAL de/audi/tghu/navi/app/map/AbstractMap.getActiveContext()Lde/audi/tghu/navi/app/map/IContext;",
        "LDC 400476", "ILOAD 1", "INVOKEINTERFACE de/audi/tghu/navi/app/map/IContext.increment(II)V",
        "ALOAD 0", "GETFIELD " + COMBI + ".env",
        "INVOKEVIRTUAL de/audi/tghu/navi/app/NavigationEnv.getFramework()Lde/audi/atip/base/IFrameworkAccess;",
        "INVOKEINTERFACE de/audi/atip/base/IFrameworkAccess.getSysConstManager()Lde/audi/atip/sysapp/carcoding/ISysConstManager;",
        "SIPUSH 4445", "INVOKEINTERFACE de/audi/atip/sysapp/carcoding/ISysConstManager.getSysConst(I)I",
        "ICONST_1", "IF_ICMPNE", "ALOAD 2",
        "INVOKEVIRTUAL de/audi/tghu/navi/app/map/AbstractMap.getSetup()Lde/audi/tghu/navi/app/map/handler/ISetupHandler;",
        "ICONST_2", "ICONST_1", "INVOKEINTERFACE de/audi/tghu/navi/app/map/handler/ISetupHandler.setAutoZoom(IZ)V",
        "ALOAD 0", "INVOKEVIRTUAL " + COMBI + ".updateMapScale()V", "RETURN",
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

    static String text(AbstractInsnNode insn) {
        String op = org.objectweb.asm.util.Printer.OPCODES[insn.getOpcode()];
        if (insn instanceof VarInsnNode) return op + " " + ((VarInsnNode) insn).var;
        if (insn instanceof FieldInsnNode) return op + " " + ((FieldInsnNode) insn).owner + "." + ((FieldInsnNode) insn).name;
        if (insn instanceof MethodInsnNode) {
            MethodInsnNode m = (MethodInsnNode) insn;
            return op + " " + m.owner + "." + m.name + m.desc;
        }
        if (insn instanceof LdcInsnNode) return op + " " + ((LdcInsnNode) insn).cst;
        if (insn instanceof IntInsnNode) return op + " " + ((IntInsnNode) insn).operand;
        return op;
    }

    static List<String> body(MethodNode m) {
        List<String> out = new ArrayList<>();
        for (AbstractInsnNode insn = m.instructions.getFirst(); insn != null; insn = insn.getNext()) {
            if (insn.getOpcode() >= 0) out.add(text(insn));
        }
        return out;
    }

    static MethodNode method(ClassNode node, String name, String desc) {
        MethodNode found = null;
        for (MethodNode m : node.methods) {
            if (m.name.equals(name) && m.desc.equals(desc)) {
                if (found != null) throw new IllegalArgumentException("Duplicate " + name + desc);
                found = m;
            }
        }
        if (found == null) throw new IllegalArgumentException("Missing " + node.name + "." + name + desc);
        return found;
    }

    static void field(ClassNode node, String name, String desc, boolean isStatic) {
        for (FieldNode f : node.fields) {
            if (f.name.equals(name)) {
                if (!f.desc.equals(desc) || ((f.access & ACC_STATIC) != 0) != isStatic)
                    throw new IllegalArgumentException(node.name + "." + name + " is " + f.desc);
                return;
            }
        }
        throw new IllegalArgumentException("Missing field " + node.name + "." + name);
    }

    static byte[] finish(ClassNode node, MethodNode patched) throws Exception {
        new Analyzer<>(new BasicVerifier()).analyze(node.name, patched);
        ClassWriter writer = new ClassWriter(ClassWriter.COMPUTE_MAXS);
        node.accept(writer);
        byte[] out = writer.toByteArray();
        if (out[7] != 48) throw new IllegalStateException(node.name + " is not a Java 1.4 class");
        return out;
    }

    static byte[] patchBridge(byte[] input) throws Exception {
        String digest = sha256(input);
        if (!BRIDGE_SHA.equals(digest)) throw new IllegalArgumentException("Unexpected ProjectionBridge " + digest);
        ClassNode node = new ClassNode();
        new ClassReader(input).accept(node, 0);
        if (node.version != V1_4) throw new IllegalArgumentException("Unexpected ProjectionBridge class version");
        for (MethodNode m : node.methods) {
            if (m.name.equals("pcm4ClusterOwned")) throw new IllegalArgumentException("Accessor already present");
        }
        field(node, "CONTEXT", "I", true);
        field(node, "ready", "Z", true);
        field(node, "stopped", "Z", true);
        field(node, "latest", "L" + BRIDGE + "$Request;", true);
        method(node, "navigation", "(I)Z");
        // CONTEXT > 0 && !stopped && ready && latest != null && navigation(latest.mapped)
        MethodNode m = new MethodNode(ACC_PUBLIC | ACC_STATIC, "pcm4ClusterOwned", "()Z", null, null);
        LabelNode no = new LabelNode();
        InsnList c = m.instructions;
        c.add(new FieldInsnNode(GETSTATIC, BRIDGE, "CONTEXT", "I"));
        c.add(new JumpInsnNode(IFLE, no));
        c.add(new FieldInsnNode(GETSTATIC, BRIDGE, "stopped", "Z"));
        c.add(new JumpInsnNode(IFNE, no));
        c.add(new FieldInsnNode(GETSTATIC, BRIDGE, "ready", "Z"));
        c.add(new JumpInsnNode(IFEQ, no));
        c.add(new FieldInsnNode(GETSTATIC, BRIDGE, "latest", "L" + BRIDGE + "$Request;"));
        c.add(new VarInsnNode(ASTORE, 0));
        c.add(new VarInsnNode(ALOAD, 0));
        c.add(new JumpInsnNode(IFNULL, no));
        c.add(new VarInsnNode(ALOAD, 0));
        c.add(new FieldInsnNode(GETFIELD, BRIDGE + "$Request", "mapped", "I"));
        c.add(new MethodInsnNode(INVOKESTATIC, BRIDGE, "navigation", "(I)Z", false));
        c.add(new InsnNode(IRETURN));
        c.add(no);
        c.add(new InsnNode(ICONST_0));
        c.add(new InsnNode(IRETURN));
        m.maxLocals = 1;
        m.maxStack = 1;
        node.methods.add(m);
        return finish(node, m);
    }

    static byte[] patchCombi(String region, byte[] input) throws Exception {
        String expected = null;
        for (String[] pin : COMBI_SHA) if (pin[0].equals(region)) expected = pin[1];
        if (expected == null) throw new IllegalArgumentException("No CombiBAPListener pin for region " + region);
        String digest = sha256(input);
        if (!expected.equals(digest)) throw new IllegalArgumentException("Unexpected " + region + " CombiBAPListener " + digest);
        ClassNode node = new ClassNode();
        new ClassReader(input).accept(node, 0);
        if (node.version != 46) throw new IllegalArgumentException("Unexpected CombiBAPListener class version " + node.version);
        field(node, "autoZoomSetting", "I", false);
        field(node, "autoZoomActive", "Z", false);
        field(node, "mapScale", "L" + DISTANCE + ";", false);
        method(node, "updateMapScale", "()V");
        MethodNode m = method(node, "setMapScale", "(I)V");
        List<String> stock = body(m);
        if (!stock.equals(List.of(STOCK_BODY))) {
            throw new IllegalArgumentException("Unexpected " + region + " setMapScale body: " + stock);
        }
        if (m.tryCatchBlocks != null && !m.tryCatchBlocks.isEmpty()) throw new IllegalArgumentException("setMapScale has handlers");
        LabelNode stockPath = new LabelNode(), unknown = new LabelNode(), join = new LabelNode();
        InsnList hook = new InsnList();
        hook.add(new VarInsnNode(ILOAD, 1));
        hook.add(new VarInsnNode(ALOAD, 0));
        hook.add(new FieldInsnNode(GETFIELD, COMBI, "autoZoomSetting", "I"));
        hook.add(new VarInsnNode(ALOAD, 0));
        hook.add(new FieldInsnNode(GETFIELD, COMBI, "autoZoomActive", "Z"));
        hook.add(new VarInsnNode(ALOAD, 0));
        hook.add(new FieldInsnNode(GETFIELD, COMBI, "mapScale", "L" + DISTANCE + ";"));
        hook.add(new JumpInsnNode(IFNULL, unknown));
        hook.add(new VarInsnNode(ALOAD, 0));
        hook.add(new FieldInsnNode(GETFIELD, COMBI, "mapScale", "L" + DISTANCE + ";"));
        hook.add(new MethodInsnNode(INVOKEVIRTUAL, DISTANCE, "getValue", "()I", false));
        hook.add(new JumpInsnNode(GOTO, join));
        hook.add(unknown);
        hook.add(new InsnNode(ICONST_M1));
        hook.add(join);
        hook.add(new MethodInsnNode(INVOKESTATIC, HELPER, "scale", "(IIZI)Z", false));
        hook.add(new JumpInsnNode(IFEQ, stockPath));
        hook.add(new VarInsnNode(ALOAD, 0));
        hook.add(new MethodInsnNode(INVOKEVIRTUAL, COMBI, "updateMapScale", "()V", false));
        hook.add(new InsnNode(RETURN));
        hook.add(stockPath);
        m.instructions.insert(hook);
        m.maxStack = Math.max(m.maxStack, 5);
        node.version = V1_4;
        byte[] out = finish(node, m);
        ClassNode check = new ClassNode();
        new ClassReader(out).accept(check, 0);
        List<String> patched = body(method(check, "setMapScale", "(I)V"));
        if (!patched.subList(patched.size() - STOCK_BODY.length, patched.size()).equals(List.of(STOCK_BODY)))
            throw new IllegalStateException("Stock setMapScale body not kept");
        return out;
    }

    public static void main(String[] args) throws Exception {
        if (args.length == 3 && args[0].equals("bridge")) {
            byte[] bridge;
            try (JarFile in = new JarFile(args[1])) {
                bridge = patchBridge(read(in, BRIDGE + ".class"));
            }
            Path out = Paths.get(args[2], BRIDGE + ".class");
            Files.createDirectories(out.getParent());
            Files.write(out, bridge);
            System.out.println("ProjectionBridge.pcm4ClusterOwned() added");
            return;
        }
        if (args.length != 6 || !args[0].equals("patch")) {
            throw new IllegalArgumentException("usage: bridge IN CLASSES | patch REGION STOCK IN CLASSES OUT");
        }
        String region = args[1];
        byte[] combi;
        try (JarFile stock = new JarFile(args[2])) {
            combi = patchCombi(region, read(stock, COMBI + ".class"));
        }
        byte[] bridge, helper = Files.readAllBytes(Paths.get(args[4], HELPER + ".class"));
        if (helper[7] != 48) throw new IllegalArgumentException(HELPER + " is not a Java 1.4 class");
        try (JarFile in = new JarFile(args[3])) {
            bridge = patchBridge(read(in, BRIDGE + ".class"));
        }
        if (!java.util.Arrays.equals(bridge, Files.readAllBytes(Paths.get(args[4], BRIDGE + ".class"))))
            throw new IllegalArgumentException("CLASSES holds another ProjectionBridge than this add-on's");
        try (JarFile addon = new JarFile(args[3]);
                JarOutputStream result = new JarOutputStream(
                    Files.newOutputStream(Paths.get(args[5]), StandardOpenOption.CREATE_NEW))) {
            for (Enumeration<JarEntry> entries = addon.entries(); entries.hasMoreElements();) {
                String name = entries.nextElement().getName();
                if (name.equals(COMBI + ".class") || name.startsWith(HELPER)) {
                    throw new IllegalArgumentException("Cluster zoom already installed in input add-on: " + name);
                }
                write(result, name, name.equals(BRIDGE + ".class") ? bridge : read(addon, name));
            }
            write(result, COMBI + ".class", combi);
            write(result, HELPER + ".class", helper);
        }
        System.out.println(region + ": CombiBAPListener.setMapScale hooked, ClusterZoom added");
    }
}
