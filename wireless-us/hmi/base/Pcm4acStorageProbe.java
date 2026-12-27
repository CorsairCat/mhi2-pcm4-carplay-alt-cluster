package local.pcm4;
/** Links patched classes in a separate JVM without constructing HMI/DSI services. */
public final class Pcm4acStorageProbe {
    public static void main(String[] args)throws Exception {
        LoadProbe.main(args);
        Class type=Class.forName("de.audi.tghu.storage.StorageAccess",false,Pcm4acStorageProbe.class.getClassLoader());
        type.getDeclaredField("PCM4AC_DB_PATCH");type.getDeclaredMethods();type.getDeclaredConstructors();
        Class.forName("de.audi.tghu.storage.Pcm4acFlush",false,Pcm4acStorageProbe.class.getClassLoader()).getDeclaredMethods();
        Class.forName("local.pcm4.Pcm4acSettings",false,Pcm4acStorageProbe.class.getClassLoader()).getDeclaredMethods();
        System.out.println("PASS: Settings storage patch selected and linked; no DB opened or written by probe");
    }
}
