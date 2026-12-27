package local.pcm4;
public final class Pcm4acScreenProbe {
    public static void main(String[] args)throws Exception {
        Pcm4acStorageProbe.main(args);
        String[] types={"de.audi.tghu.car.hmi.porschehigh.CarScreenFactory","com.elektrobit.hmi.widgets.core.ScreenWidget"};
        for(int i=0;i<types.length;i++)Class.forName(types[i],false,Pcm4acScreenProbe.class.getClassLoader()).getDeclaredField("PCM4AC_PAGE_PATCH");
        Class.forName("local.pcm4.Pcm4acPage",false,Pcm4acScreenProbe.class.getClassLoader()).getDeclaredMethods();
        System.out.println("PASS: Settings page/factory/back patches linked; no screen initialized and no DB accessed by this probe");
    }
}
