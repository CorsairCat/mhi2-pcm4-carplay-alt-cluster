import java.io.*;
import java.nio.file.*;
import java.security.*;
import java.util.*;
import java.util.jar.*;
import org.objectweb.asm.*;
import org.objectweb.asm.tree.*;
import org.objectweb.asm.tree.analysis.*;

/** Extends the exact bridge add-on (hmi/); keeps all its entries byte-for-byte. */
public final class PatchSettings implements Opcodes {
    static final String OWNER="de/audi/tghu/storage/StorageAccess";
    static final String HASH="870f3dab75d1cedf00592ca16e7cc4eb9e154e7eb69b1a10f4b0f3857a49a8a4";
    static void check(boolean okay,String message){if(!okay)throw new IllegalArgumentException(message);}
    static byte[] bytes(InputStream in)throws Exception{try(InputStream i=in;ByteArrayOutputStream o=new ByteArrayOutputStream()){byte[] b=new byte[8192];int n;while((n=i.read(b))>0)o.write(b,0,n);return o.toByteArray();}}
    static String sha(byte[] b)throws Exception{StringBuilder s=new StringBuilder();for(byte x:MessageDigest.getInstance("SHA-256").digest(b))s.append(String.format("%02x",x&255));return s.toString();}
    public static void main(String[] a)throws Exception{
        check(a.length==4,"stock.jar bridge.jar settings-classes output.jar");
        check(!Files.exists(Paths.get(a[3])),"output exists");
        byte[] original;try(JarFile j=new JarFile(a[0])){original=bytes(j.getInputStream(j.getJarEntry(OWNER+".class")));}
        check(HASH.equals(sha(original)),"MU1476 StorageAccess hash mismatch");
        ClassNode c=new ClassNode();new ClassReader(original).accept(c,0);check(c.name.equals(OWNER),"class mismatch");
        int sites=0;
        for(MethodNode m:c.methods)if(m.name.equals("<init>") && m.desc.equals("(Lde/audi/tghu/storage/StorageProvider;Lde/audi/tghu/storage/StorageStatistic;)V")){
            for(AbstractInsnNode n:m.instructions.toArray())if(n.getOpcode()==RETURN){
                LabelNode begin=new LabelNode(),end=new LabelNode(),caught=new LabelNode(),done=new LabelNode();InsnList b=new InsnList();
                b.add(begin);b.add(new VarInsnNode(ALOAD,0));b.add(new VarInsnNode(ALOAD,1));
                b.add(new MethodInsnNode(INVOKESTATIC,"local/pcm4/Pcm4acSettings","attach","(Lde/audi/atip/storage/IStorageAccess;Ljava/lang/Object;)V",false));
                b.add(end);b.add(new JumpInsnNode(GOTO,done));b.add(caught);b.add(new InsnNode(POP));b.add(done);
                m.instructions.insertBefore(n,b);m.tryCatchBlocks.add(new TryCatchBlockNode(begin,end,caught,"java/lang/Throwable"));sites++;
            }
        }
        check(sites==1,"constructor seam count");
        c.fields.add(new FieldNode(ACC_PUBLIC|ACC_STATIC|ACC_FINAL,"PCM4AC_DB_PATCH","I",null,1));
        c.version=V1_4;ClassWriter w=new ClassWriter(ClassWriter.COMPUTE_MAXS);c.accept(w);byte[] patched=w.toByteArray();
        ClassNode v=new ClassNode();new ClassReader(patched).accept(v,0);
        for(MethodNode m:v.methods)if(m.name.equals("<init>"))new Analyzer<BasicValue>(new BasicVerifier()).analyze(v.name,m);
        Map<String,byte[]> content=new TreeMap<>();
        try(JarFile j=new JarFile(a[1])){Enumeration<JarEntry> e=j.entries();while(e.hasMoreElements()){JarEntry x=e.nextElement();if(!x.isDirectory())content.put(x.getName(),bytes(j.getInputStream(x)));}}
        check(content.containsKey("local/pcm4/ProjectionBridge.class"),"bridge add-on missing");
        check(!content.containsKey(OWNER+".class"),"bridge add-on unexpectedly shadows storage");content.put(OWNER+".class",patched);
        try(java.util.stream.Stream<Path> paths=Files.walk(Paths.get(a[2]))){for(Path p:(Iterable<Path>)paths.filter(x->Files.isRegularFile(x)&&x.toString().endsWith(".class"))::iterator){
            String n=Paths.get(a[2]).relativize(p).toString().replace(File.separatorChar,'/');check(!content.containsKey(n),"duplicate class "+n);
            byte[] b=Files.readAllBytes(p);check((((b[6]&255)<<8)|(b[7]&255))<=48,"Java version");content.put(n,b);
        }}
        try(JarOutputStream j=new JarOutputStream(Files.newOutputStream(Paths.get(a[3]),StandardOpenOption.CREATE_NEW))){for(Map.Entry<String,byte[]> e:content.entrySet()){j.putNextEntry(new JarEntry(e.getKey()));j.write(e.getValue());j.closeEntry();}}
        System.out.println("PASS: exact MU1476 storage constructor attachment, guarded callback, bridge entries preserved");
    }
}
