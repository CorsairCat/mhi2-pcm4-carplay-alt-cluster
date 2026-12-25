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
import org.objectweb.asm.Label;
import org.objectweb.asm.Opcodes;
import org.objectweb.asm.tree.*;
import org.objectweb.asm.tree.analysis.Analyzer;
import org.objectweb.asm.tree.analysis.BasicVerifier;

/**
 * 0.7.14: iPod hold. On top of the PatchTel output, the media application's
 * SourceController gets one check at the entry of each of its two automatic
 * switches that run when a USB or Bluetooth source changes:
 *   checkAutomaticSourceChange  first calls Pcm4acSmiProbe.holdIpodSwitch
 *   ipodAMIandA2DPSwitch        first calls Pcm4acSmiProbe.holdIpodBtSwitch
 * When the helper returns true the method returns false at once (the stock
 * "no change" result), so slotsChanged goes on as when nothing was inserted.
 * The helpers return true only while wireless CarPlay runs and the change is
 * an iPod. Pcm4acSmiProbe is replaced by the rebuilt class; every other entry
 * is copied byte for byte.
 * 0.7.15: the two other automatic activations get the same hold, so the car
 * never pauses wireless CarPlay or takes its audio for an iPod on its own:
 *   slotsChanged             "Active media available again" (the iPod was the
 *                            last media source and its slot came back)
 *   reactivateSelectedSource start-up / file-player return of the saved source
 * Each triggerSourceActivation call there runs only when
 * Pcm4acSmiProbe.holdIpodActivation(context) is false. Choosing the iPod in
 * the source list (activateSource) stays stock. SourceController has two stock versions (the CN
 * family: MU0815, MU0816, MU0818; the US family: MU1476, MU1394, MU1101,
 * MU1502), both pinned; the two methods are the same code in both.
 *
 * Usage: PatchSrc stock.jar input-addon.jar probe-classes-dir output.jar
 */
public final class PatchSrc implements Opcodes {
    static final String SRC = "de/audi/app/media/source/SourceController";
    static final String[] SRC_SHA = {
        "5be83443de1561cb0425bfcc2e875898cd0785a551521fe1d11ef56946ab61f7",   // CN family
        "7e91fb9353c8a19c6ddc7de94ec19d31705fc3299f4e74032e32e5068fd405bc",   // US family
    };
    static final String SOURCES = "[Lde/audi/app/media/source/ISource;";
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

    private static void guard(ClassNode node, MethodNode method, String helper) throws Exception {
        LabelNode stock = new LabelNode(new Label());
        InsnList code = new InsnList();
        code.add(new VarInsnNode(ALOAD, 1));
        code.add(new MethodInsnNode(INVOKESTATIC, HELPER, helper, "(" + SOURCES + ")Z", false));
        code.add(new JumpInsnNode(IFEQ, stock));
        code.add(new InsnNode(ICONST_0));
        code.add(new InsnNode(IRETURN));
        code.add(stock);
        method.instructions.insert(code);
        new Analyzer<>(new BasicVerifier()).analyze(node.name, method);
    }

    static final String CONTEXT = "de/audi/app/media/source/ActivationContext";
    static final String TRIGGER_DESC = "(L" + CONTEXT + ";Z)V";

    /** 0.7.15: wrap each triggerSourceActivation call of the method:
     *    if (!Pcm4acSmiProbe.holdIpodActivation(ctx)) this.triggerSourceActivation(ctx, flag);
     *  The operands are parked in new locals; returns the number of calls wrapped. */
    private static int wrapTrigger(ClassNode node, MethodNode method) throws Exception {
        int wrapped = 0;
        for (AbstractInsnNode insn = method.instructions.getFirst(); insn != null; insn = insn.getNext()) {
            if (insn.getOpcode() != INVOKESPECIAL) continue;
            MethodInsnNode call = (MethodInsnNode) insn;
            if (!call.owner.equals(SRC) || !call.name.equals("triggerSourceActivation") || !call.desc.equals(TRIGGER_DESC)) continue;
            int self = method.maxLocals, context = self + 1, flag = self + 2;
            method.maxLocals += 3;
            LabelNode skip = new LabelNode(new Label());
            InsnList before = new InsnList();
            before.add(new VarInsnNode(ISTORE, flag));
            before.add(new VarInsnNode(ASTORE, context));
            before.add(new VarInsnNode(ASTORE, self));
            before.add(new VarInsnNode(ALOAD, context));
            before.add(new MethodInsnNode(INVOKESTATIC, HELPER, "holdIpodActivation", "(L" + CONTEXT + ";)Z", false));
            before.add(new JumpInsnNode(IFNE, skip));
            before.add(new VarInsnNode(ALOAD, self));
            before.add(new VarInsnNode(ALOAD, context));
            before.add(new VarInsnNode(ILOAD, flag));
            method.instructions.insertBefore(call, before);
            method.instructions.insert(call, skip);
            insn = skip;
            wrapped++;
        }
        new Analyzer<>(new BasicVerifier()).analyze(node.name, method);
        return wrapped;
    }

    static byte[] patch(byte[] stock) throws Exception {
        ClassNode node = new ClassNode();
        new ClassReader(stock).accept(node, 0);
        if (node.version < 46 || node.version > 49) throw new IllegalArgumentException("Unexpected class version " + node.version);
        int automatic = 0, bluetooth = 0, again = 0, reactivate = 0;
        for (MethodNode method : node.methods) {
            if (method.name.equals("slotsChanged") && method.desc.equals("(" + SOURCES + ")V")) again += wrapTrigger(node, method);
            if (method.name.equals("reactivateSelectedSource") && method.desc.equals("(Z)V")) reactivate += wrapTrigger(node, method);
            if (!method.desc.equals("(" + SOURCES + ")Z") || (method.access & ACC_STATIC) != 0) continue;
            if (method.name.equals("checkAutomaticSourceChange")) {
                guard(node, method, "holdIpodSwitch");
                automatic++;
            } else if (method.name.equals("ipodAMIandA2DPSwitch")) {
                guard(node, method, "holdIpodBtSwitch");
                bluetooth++;
            }
        }
        if (automatic != 1 || bluetooth != 1 || again != 1 || reactivate != 1)
            throw new IllegalStateException("hooks: checkAutomaticSourceChange " + automatic + ", ipodAMIandA2DPSwitch " + bluetooth
                + ", slotsChanged " + again + ", reactivateSelectedSource " + reactivate);
        // As PatchSmi and PatchTel: hooked stock classes are written as Java 1.4 classes.
        node.version = V1_4;
        ClassWriter writer = new ClassWriter(ClassWriter.COMPUTE_MAXS);
        node.accept(writer);
        return writer.toByteArray();
    }

    public static void main(String[] args) throws Exception {
        Path classes = Paths.get(args[2]);
        Map<String, byte[]> out = new LinkedHashMap<>();
        try (JarFile stock = new JarFile(args[0]); JarFile addon = new JarFile(args[1])) {
            byte[] src = read(stock, SRC + ".class");
            String sha = sha256(src);
            if (!sha.equals(SRC_SHA[0]) && !sha.equals(SRC_SHA[1])) throw new IllegalStateException("stock " + SRC + " is " + sha);
            if (addon.getJarEntry(SRC + ".class") != null) throw new IllegalStateException("add-on already has " + SRC);
            byte[] probe = Files.readAllBytes(classes.resolve(HELPER + ".class"));
            read(addon, HELPER + ".class");   // the input must already carry the probe
            for (Enumeration<JarEntry> e = addon.entries(); e.hasMoreElements();) {
                JarEntry entry = e.nextElement();
                if (entry.getName().startsWith(HELPER + "$")) throw new IllegalStateException("unexpected " + entry.getName());
                out.put(entry.getName(), entry.getName().equals(HELPER + ".class") ? probe : read(addon, entry.getName()));
            }
            out.put(SRC + ".class", patch(src));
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
        System.out.println("PatchSrc: " + out.size() + " entries, " + SRC + " hooked (4), " + HELPER + " replaced");
    }
}
