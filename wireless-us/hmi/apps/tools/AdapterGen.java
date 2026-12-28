import java.io.InputStream;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.Paths;
import java.util.LinkedHashMap;
import java.util.Map;
import java.util.jar.JarEntry;
import java.util.jar.JarFile;
import org.objectweb.asm.ClassReader;
import org.objectweb.asm.ClassWriter;
import org.objectweb.asm.MethodVisitor;
import org.objectweb.asm.Opcodes;
import org.objectweb.asm.Type;
import org.objectweb.asm.tree.ClassNode;
import org.objectweb.asm.tree.MethodNode;

/**
 * AdapterGen STOCK.jar CLASSES NAME INTERFACE : a Java 1.4 abstract class NAME with a no-op
 * implementation of every method of the stock listener INTERFACE (and its parents), as
 * PatchVehicle.adapter makes the shipped Pcm4ac*Adapter classes.
 */
public final class AdapterGen implements Opcodes {
    static byte[] read(JarFile jar, String name) throws Exception {
        JarEntry entry = jar.getJarEntry(name);
        if (entry == null) throw new IllegalArgumentException("Missing " + name);
        try (InputStream stream = jar.getInputStream(entry)) { return stream.readAllBytes(); }
    }

    static void collect(JarFile stock, String iface, Map<String, MethodNode> out) throws Exception {
        ClassNode node = new ClassNode();
        new ClassReader(read(stock, iface + ".class")).accept(node, 0);
        if ((node.access & ACC_INTERFACE) == 0) throw new IllegalArgumentException(iface + " is not an interface");
        for (MethodNode m : node.methods) if ((m.access & ACC_ABSTRACT) != 0) out.putIfAbsent(m.name + m.desc, m);
        for (String parent : node.interfaces) collect(stock, parent, out);
    }

    public static void main(String[] args) throws Exception {
        String name = args[2], iface = args[3];
        Map<String, MethodNode> methods = new LinkedHashMap<>();
        try (JarFile stock = new JarFile(args[0])) { collect(stock, iface, methods); }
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
            switch (Type.getReturnType(m.desc).getSort()) {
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
        Path out = Paths.get(args[1], name + ".class");
        Files.createDirectories(out.getParent());
        Files.write(out, cw.toByteArray());
        System.out.println(name + ": " + methods.size() + " methods of " + iface);
    }
}
