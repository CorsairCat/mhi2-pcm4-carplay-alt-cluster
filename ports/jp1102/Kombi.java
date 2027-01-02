// Compile the current bridge from source. Use only the stock-listener part
// of the upstream zoom patcher (its legacy bridge step needs a G11 jar).
import java.util.Enumeration;
import java.util.jar.*;
import java.nio.file.*;
public final class Kombi {
    public static void main(String[] args) throws Exception {
        String entry = PatchClusterZoom.COMBI + ".class";
        try (JarFile stock = new JarFile(args[0]); JarFile src = new JarFile(args[1]);
             JarOutputStream out = new JarOutputStream(Files.newOutputStream(Paths.get(args[3]), StandardOpenOption.CREATE_NEW))) {
            byte[] combi = PatchClusterZoom.patchCombi("jp1102", PatchClusterZoom.read(stock, entry));
            for (Enumeration<JarEntry> e = src.entries(); e.hasMoreElements();) {
                String name = e.nextElement().getName();
                PatchClusterZoom.write(out, name, PatchClusterZoom.read(src, name));
            }
            PatchClusterZoom.write(out, entry, combi);
            String zoom = "local/pcm4/ClusterZoom.class";
            PatchClusterZoom.write(out, zoom, Files.readAllBytes(Paths.get(args[2], zoom)));
        }
    }
}
