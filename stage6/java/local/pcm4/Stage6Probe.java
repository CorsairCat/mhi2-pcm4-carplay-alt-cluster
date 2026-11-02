package local.pcm4;
/** Links patched classes in a separate JVM without constructing HMI/DSI services. */
public final class Stage6Probe {
    public static void main(String[] args)throws Exception {
        LoadProbe.main(args);
        Class type=Class.forName("de.audi.tghu.storage.StorageAccess",false,Stage6Probe.class.getClassLoader());
        type.getDeclaredField("PCM4_STAGE6_DB_PATCH");type.getDeclaredMethods();type.getDeclaredConstructors();
        Class.forName("de.audi.tghu.storage.PCM4Stage6Flush",false,Stage6Probe.class.getClassLoader()).getDeclaredMethods();
        Class.forName("local.pcm4.Stage6Settings",false,Stage6Probe.class.getClassLoader()).getDeclaredMethods();
        System.out.println("PASS: Stage6 storage patch selected and linked; no DB opened or written by probe");
    }
}
