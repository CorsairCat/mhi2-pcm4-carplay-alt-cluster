package local.pcm4;
import java.lang.reflect.*;
import java.util.*;
public final class ScreenReplay {
    static <T> T stub(Class<T> c) throws Exception {
        Class u=Class.forName("sun.misc.Unsafe");Field f=u.getDeclaredField("theUnsafe");f.setAccessible(true);
        return c.cast(u.getMethod("allocateInstance",Class.class).invoke(f.get(null),c));
    }
    static Object mock(Class c,InvocationHandler job){return Proxy.newProxyInstance(c.getClassLoader(),new Class[]{c},job);}
    static void set(Object o,String name,Object v) throws Exception {
        for(Class c=o.getClass();c!=null;c=c.getSuperclass()){
            try{Field f=c.getDeclaredField(name);f.setAccessible(true);f.set(o,v instanceof InvocationHandler?mock(f.getType(),(InvocationHandler)v):v);return;}catch(NoSuchFieldException e){}
        }
        throw new NoSuchFieldException(name);
    }
    static final Map<Integer,Integer> choices=new HashMap<>();
    static boolean rvc;
    static void check(boolean ok){if(!ok)throw new AssertionError();}
}
