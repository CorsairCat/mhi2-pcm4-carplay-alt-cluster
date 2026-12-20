import java.io.File;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.Paths;
import java.nio.file.StandardOpenOption;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Enumeration;
import java.util.List;
import java.util.jar.JarEntry;
import java.util.jar.JarFile;
import java.util.jar.JarOutputStream;
import org.objectweb.asm.ClassReader;
import org.objectweb.asm.Opcodes;
import org.objectweb.asm.tree.*;

/**
 * A21 r4 cluster turn-by-turn for the region add-on (docs/REGION_PORTING.md).
 *
 *   patch REGION STOCK.jar IN.jar CLASSES OUT.jar
 *
 * IN.jar is the add-on after PatchClusterZoom. Its CombiBAPListener must be
 * exactly PatchClusterZoom.patchCombi(REGION, stock CombiBAPListener) (so the
 * stock class is pinned by the same per-region sha256). Its
 * setCombiService(CombiBAPServiceNavi) is compared instruction by instruction
 * with the stock body and then starts with
 *
 *     svc = ClusterTbt.wrap(this, svc, this.bapDistanceFormatter);
 *     ...stock body unchanged (log, combiservice = svc, updateAll())...
 *
 * OUT.jar is IN.jar with that CombiBAPListener plus local/pcm4/ClusterTbt*
 * and local/pcm4/Tbt* from CLASSES (all Java 1.4 class files).
 */
public final class PatchClusterTbt implements Opcodes {
    static final String COMBI = PatchClusterZoom.COMBI;
    static final String SERVICE = "de/audi/atip/interapp/combi/bap/navi/CombiBAPServiceNavi";
    static final String FORMATTER = "de/audi/tghu/navi/app/cluster/BAPDistanceFormatter";
    static final String HELPER = "local/pcm4/ClusterTbt";
    static final String WRAP = "(L" + COMBI + ";L" + SERVICE + ";L" + FORMATTER + ";)L" + SERVICE + ";";
    /* setCombiService of both regions (javap; identical apart from constant-pool indexes). */
    static final String[] STOCK_BODY = {
        "ALOAD 0", "GETFIELD " + COMBI + ".logChannel", "LDC 10000000", "LDC CombiBAPListener#setCombiService()",
        "INVOKEVIRTUAL de/audi/atip/log/LogChannel.log(ILjava/lang/String;)Z", "POP",
        "ALOAD 0", "ALOAD 1", "PUTFIELD " + COMBI + ".combiservice",
        "ALOAD 0", "INVOKESPECIAL " + COMBI + ".updateAll()V", "RETURN",
    };

    static byte[] patchCombi(String region, byte[] stock, byte[] zoomed) throws Exception {
        if (!Arrays.equals(PatchClusterZoom.patchCombi(region, stock), zoomed))
            throw new IllegalArgumentException("Input CombiBAPListener is not the r3 cluster-zoom class of " + region);
        ClassNode node = new ClassNode();
        new ClassReader(zoomed).accept(node, 0);
        if (node.version != V1_4) throw new IllegalArgumentException("Unexpected CombiBAPListener class version " + node.version);
        PatchClusterZoom.field(node, "bapDistanceFormatter", "L" + FORMATTER + ";", false);
        PatchClusterZoom.field(node, "combiservice", "L" + SERVICE + ";", false);
        MethodNode m = PatchClusterZoom.method(node, "setCombiService", "(L" + SERVICE + ";)V");
        if ((m.access & ACC_PUBLIC) == 0 || (m.access & ACC_STATIC) != 0) throw new IllegalArgumentException("setCombiService access");
        List<String> stockBody = code(m);
        if (!stockBody.equals(List.of(STOCK_BODY)))
            throw new IllegalArgumentException("Unexpected " + region + " setCombiService body: " + stockBody);
        if (m.tryCatchBlocks != null && !m.tryCatchBlocks.isEmpty()) throw new IllegalArgumentException("setCombiService has handlers");
        InsnList hook = new InsnList();
        hook.add(new VarInsnNode(ALOAD, 0));
        hook.add(new VarInsnNode(ALOAD, 1));
        hook.add(new VarInsnNode(ALOAD, 0));
        hook.add(new FieldInsnNode(GETFIELD, COMBI, "bapDistanceFormatter", "L" + FORMATTER + ";"));
        hook.add(new MethodInsnNode(INVOKESTATIC, HELPER, "wrap", WRAP, false));
        hook.add(new VarInsnNode(ASTORE, 1));
        m.instructions.insert(hook);
        m.maxStack = Math.max(m.maxStack, 3);
        byte[] out = PatchClusterZoom.finish(node, m);
        ClassNode check = new ClassNode();
        new ClassReader(out).accept(check, 0);
        List<String> patched = code(PatchClusterZoom.method(check, "setCombiService", "(L" + SERVICE + ";)V"));
        List<String> expected = new ArrayList<>(List.of("ALOAD 0", "ALOAD 1", "ALOAD 0",
            "GETFIELD " + COMBI + ".bapDistanceFormatter", "INVOKESTATIC " + HELPER + ".wrap" + WRAP, "ASTORE 1"));
        expected.addAll(List.of(STOCK_BODY));
        if (!patched.equals(expected)) throw new IllegalStateException("Patched setCombiService: " + patched);
        /* setMapScale keeps the r3 zoom hook. */
        if (!PatchClusterZoom.body(PatchClusterZoom.method(check, "setMapScale", "(I)V")).toString().contains("local/pcm4/ClusterZoom.scale"))
            throw new IllegalStateException("cluster zoom hook lost");
        return out;
    }

    /** The body without the NOP padding the JXE conversion left after the last RETURN (unreachable). */
    static List<String> code(MethodNode m) {
        List<String> out = new ArrayList<>(PatchClusterZoom.body(m));
        while (!out.isEmpty() && out.get(out.size() - 1).equals("NOP")) out.remove(out.size() - 1);
        return out;
    }

    static boolean helper(String name) {
        return name.startsWith("local/pcm4/ClusterTbt") || name.startsWith("local/pcm4/Tbt");
    }

    public static void main(String[] args) throws Exception {
        if (args.length != 6 || !args[0].equals("patch"))
            throw new IllegalArgumentException("usage: patch REGION STOCK IN CLASSES OUT");
        String region = args[1];
        byte[] combi;
        try (JarFile stock = new JarFile(args[2]); JarFile in = new JarFile(args[3])) {
            combi = patchCombi(region, PatchClusterZoom.read(stock, COMBI + ".class"), PatchClusterZoom.read(in, COMBI + ".class"));
        }
        List<String> helpers = new ArrayList<>();
        Path base = Paths.get(args[4]);
        File[] files = base.resolve("local/pcm4").toFile().listFiles();
        for (int i = 0; files != null && i < files.length; i++) {
            String name = "local/pcm4/" + files[i].getName();
            if (helper(name) && name.endsWith(".class")) helpers.add(name);
        }
        java.util.Collections.sort(helpers);
        for (String need : List.of("ClusterTbt", "ClusterTbt$Reader", "ClusterTbt$StockUnits", "TbtGate", "TbtRoute",
                                   "TbtMapper", "TbtOutput"))
            if (!helpers.contains("local/pcm4/" + need + ".class")) throw new IllegalArgumentException("Missing " + need);
        try (JarFile addon = new JarFile(args[3]);
                JarOutputStream result = new JarOutputStream(
                    Files.newOutputStream(Paths.get(args[5]), StandardOpenOption.CREATE_NEW))) {
            for (Enumeration<JarEntry> entries = addon.entries(); entries.hasMoreElements();) {
                String name = entries.nextElement().getName();
                if (helper(name)) throw new IllegalArgumentException("Cluster turn-by-turn already installed: " + name);
                PatchClusterZoom.write(result, name, name.equals(COMBI + ".class") ? combi : PatchClusterZoom.read(addon, name));
            }
            for (String name : helpers) {
                byte[] data = Files.readAllBytes(base.resolve(name));
                if (data[7] != 48) throw new IllegalArgumentException(name + " is not a Java 1.4 class");
                PatchClusterZoom.write(result, name, data);
            }
        }
        System.out.println(region + ": CombiBAPListener.setCombiService wraps the service (ClusterTbt), "
            + helpers.size() + " classes added");
    }
}
