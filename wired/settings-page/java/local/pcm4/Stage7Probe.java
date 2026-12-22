package local.pcm4;
public final class Stage7Probe {
    public static void main(String[] args)throws Exception {
        Stage6Probe.main(args);
        String[] types={"de.audi.tghu.car.hmi.porschehigh.CarScreenFactory","com.elektrobit.hmi.widgets.core.ScreenWidget"};
        for(int i=0;i<types.length;i++)Class.forName(types[i],false,Stage7Probe.class.getClassLoader()).getDeclaredField("PCM4_STAGE7_PATCH");
        Class.forName("local.pcm4.Stage7Page",false,Stage7Probe.class.getClassLoader()).getDeclaredMethods();
        System.out.println("PASS: Stage7 page/factory/back patches linked; no screen initialized and no DB accessed by this probe");
    }
}
