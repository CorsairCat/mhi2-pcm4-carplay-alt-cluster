package local.pcm4;

import de.audi.atip.base.IFrameworkAccess;
import de.audi.atip.hmi.model.AbstractModelBank;
import de.audi.atip.log.NullLogChannel;
import java.lang.reflect.*;
import java.util.Arrays;
import org.dsi.ifc.displaymanagement.DisplayContext;

/** Exercise the actual JP PGen2 context factory with simulated vehicle inputs. */
public final class JPDisplayTest {
    static void check(boolean ok, String why) { if (!ok) throw new AssertionError(why); }

    static Field field(Class<?> c, String name) throws Exception {
        for (; c != null; c = c.getSuperclass()) {
            try {
                Field f = c.getDeclaredField(name);
                f.setAccessible(true);
                return f;
            } catch (NoSuchFieldException next) {}
        }
        throw new NoSuchFieldException(name);
    }

    static DisplayContext[] contexts(int kombi) throws Exception {
        Class<?> dm = Class.forName("de.audi.tghu.fwhmi.pgen2.DisplayManagerPGen2");
        // No constructor: production startup would require a live DSI.
        Class<?> unsafe = Class.forName("sun.misc.Unsafe");
        Object mock = unsafe.getMethod("allocateInstance",Class.class).invoke(field(unsafe,"theUnsafe").get(null),dm);
        field(dm,"framework").set(mock, Proxy.newProxyInstance(dm.getClassLoader(),
            new Class[]{IFrameworkAccess.class}, (proxy,m,args) -> {
                if (m.getName().equals("getKombiType")) return kombi;
                if (m.getName().equals("isByGen2")) return false;
                throw new AssertionError(m.getName());
            }));
        Method define = dm.getDeclaredMethod("defineContexts");
        define.setAccessible(true);
        define.invoke(mock);
        return (DisplayContext[])field(dm,"dc").get(mock);
    }

    public static void main(String[] args) throws Exception {
        AbstractModelBank.initLogging(name -> NullLogChannel.getInstance());
        java.nio.file.Path temp=java.nio.file.Files.createTempFile("jpmap",".level");
        ProjectionBridge.levelPath=temp.toString();
        Method paused=ProjectionBridge.class.getDeclaredMethod("jpPaused");
        paused.setAccessible(true);
        for(String value:new String[]{"0","0\n","0\r\n","00","01","0\n1","","1"}) {
            java.nio.file.Files.write(temp,value.getBytes("US-ASCII"));
            check((Boolean)paused.invoke(null)==(value.equals("0")||value.equals("0\n")||value.equals("0\r\n")),"level file");
        }
        java.nio.file.Files.delete(temp);
        check(!(Boolean)paused.invoke(null),"RAM cleared");
        boolean enabled = "900".equals(System.getProperty("pcm4.cluster.context"));
        DisplayContext[] dc = contexts(4);
        check(dc.length == (enabled ? 159 : 158), "G24 length " + dc.length);
        check(Arrays.equals(dc[72].getDisplayableList(),new int[]{33}), "factory map");
        check(Arrays.equals(dc[76].getDisplayableList(),new int[]{58}), "factory 76 preserved");
        check(dc[151].getId() == 151 && dc[155].getId() == 155, "KDK preserved");
        if (!enabled) {
            check(ProjectionBridge.projectionDisplayables(900)==null, "disabled");
            System.out.println("PASS: display opt-in guard");
            return;
        }
        check(dc[158].getId()==900 && Arrays.equals(dc[158].getDisplayableList(),new int[]{58}), "alias");
        check(ProjectionBridge.select(null,72,72,0,null)==72,"main screen");
        Method nav = ProjectionBridge.class.getDeclaredMethod("navigation",int.class);
        nav.setAccessible(true);
        for (int id=0; id<158; ++id)
            check(((Boolean)nav.invoke(null,id))==(id==72), "eligible page " + id);
        if (args.length>0) {
            dc = Arrays.copyOf(dc,158);
            dc[76] = new DisplayContext(76,new int[]{60});
        }
        check(ProjectionBridge.contexts(dc)==dc && ProjectionBridge.projectionDisplayables(900)==null,
              "collision or unknown layer must stop");
        System.out.println("PASS: JP PGen2 context declaration and ownership guards");
    }
}
