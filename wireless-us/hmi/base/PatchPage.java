import java.io.*;
import java.nio.file.*;
import java.security.*;
import java.util.*;
import java.util.jar.*;
import org.objectweb.asm.*;
import org.objectweb.asm.tree.*;
import org.objectweb.asm.tree.analysis.*;

public final class PatchPage implements Opcodes {
    static final String FACTORY="de/audi/tghu/car/hmi/porschehigh/CarScreenFactory";
    static final String SCREEN="com/elektrobit/hmi/widgets/core/ScreenWidget";
    static final String HELPER="local/pcm4/Pcm4acPage";
    static void check(boolean okay,String message){if(!okay)throw new IllegalArgumentException(message);}
    static byte[] bytes(InputStream in)throws Exception{try(InputStream i=in;ByteArrayOutputStream o=new ByteArrayOutputStream()){byte[] b=new byte[8192];int n;while((n=i.read(b))>0)o.write(b,0,n);return o.toByteArray();}}
    static String sha(byte[] b)throws Exception{StringBuilder s=new StringBuilder();for(byte x:MessageDigest.getInstance("SHA-256").digest(b))s.append(String.format("%02x",x&255));return s.toString();}
    static byte[] patch(byte[] b,String owner,String hash)throws Exception {
        check(sha(b).equals(hash),"MU1476 class hash mismatch: "+owner);
        ClassNode c=new ClassNode();new ClassReader(b).accept(c,0);check(c.name.equals(owner),"class name mismatch");
        int sites=0;List<MethodNode> changed=new ArrayList<>();
        for(MethodNode m:c.methods) {
            if(owner.equals(FACTORY) && m.name.equals("createScreen") && m.desc.equals("(II)Lde/audi/atip/hmi/view/Screen;")) {
                for(AbstractInsnNode n:m.instructions.toArray())if(n instanceof MethodInsnNode) {
                    MethodInsnNode call=(MethodInsnNode)n;
                    if(!call.owner.equals("de/audi/tghu/car/hmi/porschehigh/CarScreenBag3") || !call.name.equals("carSettingsCar"))continue;
                    AbstractInsnNode next=n.getNext();while(next!=null && next.getOpcode()<0)next=next.getNext();
                    check(next!=null && next.getOpcode()==ARETURN,"factory return seam changed");
                    int slot=m.maxLocals++;LabelNode begin=new LabelNode(),end=new LabelNode(),caught=new LabelNode(),done=new LabelNode();InsnList x=new InsnList();
                    x.add(new VarInsnNode(ASTORE,slot));x.add(begin);x.add(new VarInsnNode(ALOAD,slot));
                    x.add(new MethodInsnNode(INVOKESTATIC,HELPER,"decorate","(Lde/audi/atip/hmi/view/Screen;)Lde/audi/atip/hmi/view/Screen;",false));
                    x.add(new VarInsnNode(ASTORE,slot));x.add(end);x.add(new JumpInsnNode(GOTO,done));x.add(caught);x.add(new InsnNode(POP));x.add(done);x.add(new VarInsnNode(ALOAD,slot));
                    m.instructions.insert(n,x);m.tryCatchBlocks.add(new TryCatchBlockNode(begin,end,caught,"java/lang/Throwable"));sites++;changed.add(m);
                }
            }
            if(owner.equals(SCREEN) && ((m.name.equals("keyPressed") || m.name.equals("keyReleased")) && m.desc.equals("(Lde/audi/atip/hmi/event/KeyEvent;)V") || m.name.equals("disconnecting") && m.desc.equals("()V"))) {
                boolean leave=m.name.equals("disconnecting");LabelNode begin=new LabelNode(),end=new LabelNode(),caught=new LabelNode(),done=new LabelNode();InsnList x=new InsnList();
                x.add(begin);x.add(new VarInsnNode(ALOAD,0));
                if(leave)x.add(new MethodInsnNode(INVOKESTATIC,HELPER,"leaving","(L"+SCREEN+";)V",false));
                else {x.add(new VarInsnNode(ALOAD,1));x.add(new InsnNode(m.name.equals("keyReleased")?ICONST_1:ICONST_0));x.add(new MethodInsnNode(INVOKESTATIC,HELPER,"back","(L"+SCREEN+";Lde/audi/atip/hmi/event/KeyEvent;Z)Z",false));}
                x.add(end);
                if(!leave){x.add(new JumpInsnNode(IFEQ,done));x.add(new InsnNode(RETURN));}
                else x.add(new JumpInsnNode(GOTO,done));
                x.add(caught);x.add(new InsnNode(POP));x.add(done);
                if(leave)m.instructions.insert(x);
                else {
                    AbstractInsnNode seam=null;int consumed=0;
                    for(AbstractInsnNode n:m.instructions.toArray())if(n instanceof MethodInsnNode) {
                        MethodInsnNode call=(MethodInsnNode)n;
                        if(call.owner.equals("de/audi/atip/hmi/event/KeyEvent")&&call.name.equals("isConsumed")&&++consumed==2) {
                            seam=n.getNext();while(seam!=null&&seam.getOpcode()<0)seam=seam.getNext();
                            check(seam!=null&&seam.getOpcode()==IFNE,"popup consumption seam changed");break;
                        }
                    }
                    check(seam!=null,"popup-first dispatch seam absent");m.instructions.insert(seam,x);
                }
                m.tryCatchBlocks.add(0,new TryCatchBlockNode(begin,end,caught,"java/lang/Throwable"));sites++;changed.add(m);
            }
        }
        check(sites==(owner.equals(FACTORY)?1:3),"unexpected patch-site count: "+owner);
        c.fields.add(new FieldNode(ACC_PUBLIC|ACC_STATIC|ACC_FINAL,"PCM4AC_PAGE_PATCH","I",null,1));c.version=V1_4;
        ClassWriter w=new ClassWriter(ClassWriter.COMPUTE_MAXS);c.accept(w);byte[] result=w.toByteArray();
        ClassNode verified=new ClassNode();new ClassReader(result).accept(verified,0);
        for(MethodNode m:verified.methods)for(MethodNode old:changed)if(m.name.equals(old.name)&&m.desc.equals(old.desc))new Analyzer<BasicValue>(new BasicVerifier()).analyze(owner,m);
        System.out.println("PASS: "+owner+" exact stock identity, "+sites+" guarded seams and ASM verification");return result;
    }
    public static void main(String[] a)throws Exception {
        check(a.length==4,"stock.jar settings.jar classes output.jar");check(!Files.exists(Paths.get(a[3])),"output exists");
        Map<String,byte[]> content=new TreeMap<>();
        try(JarFile j=new JarFile(a[1])){Enumeration<JarEntry> e=j.entries();while(e.hasMoreElements()){JarEntry n=e.nextElement();if(!n.isDirectory())content.put(n.getName(),bytes(j.getInputStream(n)));}}
        check(content.containsKey("local/pcm4/Pcm4acSettings.class"),"settings base missing");
        try(JarFile j=new JarFile(a[0])) {
            check(!content.containsKey(FACTORY+".class")&&!content.containsKey(SCREEN+".class"),"base already contains UI override");
            content.put(FACTORY+".class",patch(bytes(j.getInputStream(j.getJarEntry(FACTORY+".class"))),FACTORY,"9f0e9c3733dc1d82826b0fc78b5232960c010f4e8760508c9b16722afb16e5ef"));
            content.put(SCREEN+".class",patch(bytes(j.getInputStream(j.getJarEntry(SCREEN+".class"))),SCREEN,"4a813bcb8a1ac9a59631dabff7cf58af5b10bea4692089913025f5f976b4b915"));
        }
        try(java.util.stream.Stream<Path> paths=Files.walk(Paths.get(a[2]))){for(Path p:(Iterable<Path>)paths.filter(x->Files.isRegularFile(x)&&x.toString().endsWith(".class"))::iterator){String n=Paths.get(a[2]).relativize(p).toString().replace(File.separatorChar,'/');check(!content.containsKey(n),"duplicate class");content.put(n,Files.readAllBytes(p));}}
        try(JarOutputStream j=new JarOutputStream(Files.newOutputStream(Paths.get(a[3]),StandardOpenOption.CREATE_NEW))){for(Map.Entry<String,byte[]> e:content.entrySet()){j.putNextEntry(new JarEntry(e.getKey()));j.write(e.getValue());j.closeEntry();}}
        System.out.println("PASS: settings entries retained byte-for-byte; the page adds Java UI overrides only");
    }
}
