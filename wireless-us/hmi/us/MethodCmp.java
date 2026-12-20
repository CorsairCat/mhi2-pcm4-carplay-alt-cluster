import java.util.*;
import java.util.jar.*;
import java.io.*;
import org.objectweb.asm.*;
import org.objectweb.asm.tree.*;
import org.objectweb.asm.util.*;

/** MethodCmp CN.jar US.jar prefix...: per-method normalized bytecode compare (synthetic access$NNN numbers and nops ignored). */
public class MethodCmp {
    static byte[] read(JarFile j, String n) throws Exception {
        JarEntry e = j.getJarEntry(n); if (e == null) return null;
        try (InputStream s = j.getInputStream(e)) { return s.readAllBytes(); }
    }
    static JarFile cur;
    static Map<String, String> accCache = new HashMap<>();
    /** Canonical form of a synthetic accessor: its own body, so a renumbered accessor compares by what it does. */
    static String accessor(String owner, String name, String desc) throws Exception {
        String key = cur.getName() + owner + name + desc;
        if (accCache.containsKey(key)) return accCache.get(key);
        byte[] b = read(cur, owner + ".class");
        String r = "?" + name;
        if (b != null) {
            ClassNode c = new ClassNode(); new ClassReader(b).accept(c, ClassReader.SKIP_DEBUG);
            for (MethodNode m : c.methods) if (m.name.equals(name) && m.desc.equals(desc)) {
                StringBuilder sb = new StringBuilder();
                for (AbstractInsnNode i : m.instructions.toArray()) {
                    if (i instanceof FieldInsnNode) sb.append(((FieldInsnNode) i).owner).append('.').append(((FieldInsnNode) i).name).append(';');
                    else if (i instanceof MethodInsnNode) sb.append(((MethodInsnNode) i).owner).append('.').append(((MethodInsnNode) i).name).append(((MethodInsnNode) i).desc).append(';');
                }
                r = "ACC[" + sb + "]";
            }
        }
        accCache.put(key, r);
        return r;
    }
    static Map<String, String> methods(byte[] b) throws Exception {
        Map<String, String> out = new TreeMap<>();
        if (b == null) return out;
        ClassNode c = new ClassNode(); new ClassReader(b).accept(c, ClassReader.SKIP_DEBUG);
        for (MethodNode m : c.methods) {
            Textifier t = new Textifier(); TraceMethodVisitor v = new TraceMethodVisitor(t);
            for (AbstractInsnNode i : m.instructions.toArray()) { if (i.getOpcode() == Opcodes.NOP) continue;
                if (i instanceof MethodInsnNode && ((MethodInsnNode) i).name.startsWith("access$")) {
                    MethodInsnNode mi = (MethodInsnNode) i;
                    i = new MethodInsnNode(mi.getOpcode(), mi.owner, accessor(mi.owner, mi.name, mi.desc).replace('$', '_'), mi.desc, mi.itf);
                }
                i.accept(v); }
            for (TryCatchBlockNode tc : m.tryCatchBlocks) tc.accept(v);
            StringWriter w = new StringWriter(); t.print(new PrintWriter(w));
            String body = w.toString().replaceAll("access\\$\\d+", "access\\$N");
            String key = m.name.matches("access\\$\\d+") ? "access$N" + m.desc + "#" + accessor(c.name, m.name, m.desc).hashCode() : m.name + m.desc;
            out.put(key, body);
        }
        StringBuilder f = new StringBuilder();
        for (FieldNode fn : c.fields) f.append(fn.access).append(' ').append(fn.name).append(fn.desc).append('\n');
        out.put("<fields>", f.toString());
        out.put("<super>", c.superName + " " + c.interfaces);
        return out;
    }
    public static void main(String[] a) throws Exception {
        JarFile cn = new JarFile(a[0]), us = new JarFile(a[1]);
        boolean show = Boolean.getBoolean("show");
        for (int k = 2; k < a.length; k++) {
            String n = a[k] + ".class";
            cur = cn; Map<String, String> x = methods(read(cn, n)); cur = us; Map<String, String> y = methods(read(us, n));
            List<String> diff = new ArrayList<>();
            for (String key : new TreeSet<>(union(x.keySet(), y.keySet())))
                if (!Objects.equals(x.get(key), y.get(key))) diff.add((x.containsKey(key) ? "" : "+US ") + (y.containsKey(key) ? "" : "-US ") + key);
            System.out.println((diff.isEmpty() ? "EQUIV " : "DIFF  ") + a[k] + (diff.isEmpty() ? "" : " " + diff));
            if (show) for (String d : diff) { String key = d.replaceFirst("^[+-]US ", "");
                System.out.println("--- CN " + key + "\n" + x.get(key) + "--- US\n" + y.get(key)); }
        }
    }
    static Set<String> union(Set<String> p, Set<String> q) { Set<String> s = new HashSet<>(p); s.addAll(q); return s; }
}
