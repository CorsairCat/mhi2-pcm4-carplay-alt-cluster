import java.io.*;
import java.nio.file.*;
import java.util.*;
import java.util.jar.*;

/**
 * Builds a profile's add-on from the shipped US add-on when only the stock
 * CarScreenFactory differs: the PatchPage seam is applied to the profile's own
 * stock class (exact hash pinned below), and that class replaces the US one.
 * Every other entry is copied byte for byte.
 *
 * usage: PatchFactoryFor PROFILE US_ADDON.jar PROFILE_STOCK.jar OUT.jar
 *
 * MU1022: CarScreenFactory differs from MU1476/MU1101 only in the trip page
 * personal data field 4 (two visibility methods swapped, one condition);
 * the other 852 stock classes the US add-on touches are identical.
 */
public final class PatchFactoryFor {
    static final Map<String,String> STOCK=new HashMap<>();
    static {
        STOCK.put("mu1022","a962db8879003a6506e22a75c394440625084cfd5b3abfb1d8b02556e0c59e14");
    }
    public static void main(String[] a)throws Exception {
        PatchPage.check(a.length==4,"PROFILE us-addon.jar profile-stock.jar output.jar");
        String hash=STOCK.get(a[0]);PatchPage.check(hash!=null,"unknown profile "+a[0]);
        PatchPage.check(!Files.exists(Paths.get(a[3])),"output exists");
        String entry=PatchPage.FACTORY+".class";
        Map<String,byte[]> content=new TreeMap<>();
        try(JarFile j=new JarFile(a[1])){Enumeration<JarEntry> e=j.entries();while(e.hasMoreElements()){JarEntry n=e.nextElement();if(!n.isDirectory())content.put(n.getName(),PatchPage.bytes(j.getInputStream(n)));}}
        PatchPage.check(content.containsKey(entry),"US add-on has no "+entry);
        byte[] patched;
        try(JarFile j=new JarFile(a[2])){JarEntry n=j.getJarEntry(entry);PatchPage.check(n!=null,"stock jar has no "+entry);patched=PatchPage.patch(PatchPage.bytes(j.getInputStream(n)),PatchPage.FACTORY,hash);}
        content.put(entry,patched);
        try(JarOutputStream j=new JarOutputStream(Files.newOutputStream(Paths.get(a[3]),StandardOpenOption.CREATE_NEW))){for(Map.Entry<String,byte[]> e:content.entrySet()){j.putNextEntry(new JarEntry(e.getKey()));j.write(e.getValue());j.closeEntry();}}
        System.out.println("PASS: "+a[0]+" CarScreenFactory "+PatchPage.sha(patched)+"; "+(content.size()-1)+" other entries copied");
    }
}
