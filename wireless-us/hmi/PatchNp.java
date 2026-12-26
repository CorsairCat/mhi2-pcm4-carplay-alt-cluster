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
import org.objectweb.asm.tree.ClassNode;
import org.objectweb.asm.tree.FieldInsnNode;
import org.objectweb.asm.tree.InsnList;
import org.objectweb.asm.tree.MethodInsnNode;
import org.objectweb.asm.tree.MethodNode;
import org.objectweb.asm.tree.VarInsnNode;
import org.objectweb.asm.tree.analysis.Analyzer;
import org.objectweb.asm.tree.analysis.BasicVerifier;

/**
 * 0.7.16: cluster song log. On top of the PatchSrc output, the cluster audio
 * module (BAP) gets a static call at the entry of five stock methods, so the
 * boot log shows what the HMI hands to the cluster for CarPlay:
 *   AbstractAppConnectorAudio.updateCurrentStation       Pcm4acSmiProbe.clusterStation(app, focus, info)
 *   AbstractAppConnectorAudio.sendCurrentStationProperties Pcm4acSmiProbe.clusterSend(app, function sync)
 *   AbstractAppConnectorAudio.updateActiveSource         Pcm4acSmiProbe.clusterSource(app, focus, source)
 *   AbstractAppConnectorAudio.updateActiveInfoState      Pcm4acSmiProbe.clusterInfoState(app, focus, state)
 *   AudioApplicationInFocusHandler.updateAudioFocus      Pcm4acSmiProbe.clusterFocus(scope, context, app before)
 * Logging only: the calls take values the method already has and change
 * nothing. Both classes are the same bytes in the CN and US families and are
 * pinned. Pcm4acSmiProbe is replaced by the rebuilt class; every other entry is
 * copied byte for byte.
 *
 * Usage: PatchNp stock.jar input-addon.jar probe-classes-dir output.jar
 */
public final class PatchNp implements Opcodes {
    static final String PKG = "de/audi/app/combi/bap/app/audio/";
    static final String AUDIO = PKG + "AbstractAppConnectorAudio";
    static final String FOCUS = PKG + "AudioApplicationInFocusHandler";
    static final String AUDIO_SHA = "4bb55a77e748cb7455f4af615224f57a18b2b46aaf38d0362166279c7e0cd913";
    static final String FOCUS_SHA = "3a8944c02a8e1269d4de94c3354d226eb3ee391a1a7712da0cbd9860e0249283";
    static final String HELPER = "local/pcm4/Pcm4acSmiProbe";
    static final String DATA = "de/audi/atip/interapp/combi/bap/audio/data/";
    static final String INFO = "L" + DATA + "CombiBAPCurrentStationInfo;";
    static final String SOURCE = "L" + DATA + "CombiBAPAudioSource;";
    static final String LIST_STATES = "L" + PKG + "CombiBAPAudioListStates;";
    static final String MODULE = "de/audi/app/bap/fw/AbstractBAPModuleFSG";
    static final String SYNC = "Lde/audi/app/bap/fw/functionsync/IFunctionSynchronizationHandler;";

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

    private static InsnList appAndFocus() {
        InsnList code = new InsnList();
        code.add(new VarInsnNode(ALOAD, 0));
        code.add(new MethodInsnNode(INVOKEVIRTUAL, AUDIO, "getAudioApplication", "()I", false));
        code.add(new VarInsnNode(ALOAD, 0));
        code.add(new MethodInsnNode(INVOKEVIRTUAL, AUDIO, "isAudioApplicationInFocus", "()Z", false));
        return code;
    }

    private static byte[] write(ClassNode node) {
        // As PatchSmi, PatchTel and PatchSrc: hooked stock classes are written as Java 1.4 classes.
        node.version = V1_4;
        ClassWriter writer = new ClassWriter(ClassWriter.COMPUTE_MAXS);
        node.accept(writer);
        return writer.toByteArray();
    }

    private static ClassNode load(byte[] stock) {
        ClassNode node = new ClassNode();
        new ClassReader(stock).accept(node, 0);
        if (node.version < 46 || node.version > 49) throw new IllegalArgumentException("Unexpected class version " + node.version);
        return node;
    }

    static byte[] patchAudio(byte[] stock) throws Exception {
        ClassNode node = load(stock);
        int station = 0, send = 0, source = 0, info = 0;
        for (MethodNode method : node.methods) {
            InsnList code = null;
            if (method.name.equals("updateCurrentStation") && method.desc.equals("(" + INFO + ")V")) {
                code = appAndFocus();
                code.add(new VarInsnNode(ALOAD, 1));
                code.add(new MethodInsnNode(INVOKESTATIC, HELPER, "clusterStation", "(IZ" + INFO + ")V", false));
                station++;
            } else if (method.name.equals("sendCurrentStationProperties") && method.desc.equals("()V")) {
                code = new InsnList();
                code.add(new VarInsnNode(ALOAD, 0));
                code.add(new MethodInsnNode(INVOKEVIRTUAL, AUDIO, "getAudioApplication", "()I", false));
                code.add(new VarInsnNode(ALOAD, 0));
                code.add(new FieldInsnNode(GETFIELD, AUDIO, "moduleFsg", "L" + MODULE + ";"));
                code.add(new MethodInsnNode(INVOKEVIRTUAL, MODULE, "getFunctionSynchronizationHandler", "()" + SYNC, false));
                code.add(new MethodInsnNode(INVOKESTATIC, HELPER, "clusterSend", "(I" + SYNC + ")V", false));
                send++;
            } else if (method.name.equals("updateActiveSource") && method.desc.equals("(" + SOURCE + LIST_STATES + ")V")) {
                code = appAndFocus();
                code.add(new VarInsnNode(ALOAD, 1));
                code.add(new MethodInsnNode(INVOKESTATIC, HELPER, "clusterSource", "(IZ" + SOURCE + ")V", false));
                source++;
            } else if (method.name.equals("updateActiveInfoState") && method.desc.equals("(I)V")) {
                code = appAndFocus();
                code.add(new VarInsnNode(ILOAD, 1));
                code.add(new MethodInsnNode(INVOKESTATIC, HELPER, "clusterInfoState", "(IZI)V", false));
                info++;
            }
            if (code == null) continue;
            method.instructions.insert(code);
            new Analyzer<>(new BasicVerifier()).analyze(node.name, method);
        }
        if (station != 1 || send != 1 || source != 1 || info != 1)
            throw new IllegalStateException("hooks: updateCurrentStation " + station + ", sendCurrentStationProperties " + send
                + ", updateActiveSource " + source + ", updateActiveInfoState " + info);
        return write(node);
    }

    static byte[] patchFocus(byte[] stock) throws Exception {
        ClassNode node = load(stock);
        int focus = 0;
        for (MethodNode method : node.methods) {
            if (!method.name.equals("updateAudioFocus") || !method.desc.equals("(II)V")) continue;
            InsnList code = new InsnList();
            code.add(new VarInsnNode(ILOAD, 1));
            code.add(new VarInsnNode(ILOAD, 2));
            code.add(new VarInsnNode(ALOAD, 0));
            code.add(new FieldInsnNode(GETFIELD, FOCUS, "audioApplicationInFocus", "I"));
            code.add(new MethodInsnNode(INVOKESTATIC, HELPER, "clusterFocus", "(III)V", false));
            method.instructions.insert(code);
            new Analyzer<>(new BasicVerifier()).analyze(node.name, method);
            focus++;
        }
        if (focus != 1) throw new IllegalStateException("hooks: updateAudioFocus " + focus);
        return write(node);
    }

    public static void main(String[] args) throws Exception {
        Path classes = Paths.get(args[2]);
        Map<String, byte[]> out = new LinkedHashMap<>();
        try (JarFile stock = new JarFile(args[0]); JarFile addon = new JarFile(args[1])) {
            byte[] audio = read(stock, AUDIO + ".class");
            byte[] focus = read(stock, FOCUS + ".class");
            if (!sha256(audio).equals(AUDIO_SHA)) throw new IllegalStateException("stock " + AUDIO + " is " + sha256(audio));
            if (!sha256(focus).equals(FOCUS_SHA)) throw new IllegalStateException("stock " + FOCUS + " is " + sha256(focus));
            for (String name : new String[] { AUDIO, FOCUS })
                if (addon.getJarEntry(name + ".class") != null) throw new IllegalStateException("add-on already has " + name);
            byte[] probe = Files.readAllBytes(classes.resolve(HELPER + ".class"));
            read(addon, HELPER + ".class");   // the input must already carry the probe
            for (Enumeration<JarEntry> e = addon.entries(); e.hasMoreElements();) {
                JarEntry entry = e.nextElement();
                if (entry.getName().startsWith(HELPER + "$")) throw new IllegalStateException("unexpected " + entry.getName());
                out.put(entry.getName(), entry.getName().equals(HELPER + ".class") ? probe : read(addon, entry.getName()));
            }
            out.put(AUDIO + ".class", patchAudio(audio));
            out.put(FOCUS + ".class", patchFocus(focus));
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
        System.out.println("PatchNp: " + out.size() + " entries, " + AUDIO + " hooked (4), " + FOCUS + " hooked (1), "
            + HELPER + " replaced");
    }
}
