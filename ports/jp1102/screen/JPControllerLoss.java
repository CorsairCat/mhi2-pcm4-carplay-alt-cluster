package local.pcm4;
import static local.pcm4.ScreenReplay.*;
import java.nio.file.*;
public final class JPControllerLoss {
    public static void main(String[] args)throws Exception{
        ScreenCycles t=new ScreenCycles();
        t.lost=true;
        t.setup();
        t.write("jp15-ready","jp971-public-v2\n");
        Pcm4acWirelessFix.jp21Path="run/jp21-main";
        Files.delete(Paths.get("run/session.media"));
        String token=System.currentTimeMillis()+"-234-1";
        t.write("jp18-control-lost",token+"\n");
        String owned=token+" bt:"+t.key+"\n";
        t.write("jp191-owner",owned);
        check(Pcm4acWirelessFix.jp22Lost(t.device)!=null);
        for(String path:new String[]{"jp-request","jp191-hold","jp191-gate","jp-state","session.media","session.verified","ipod1"}){
            t.write(path,"1");
            check(Pcm4acWirelessFix.jp22Lost(t.device)==null);
            Files.delete(Paths.get("run",path));
        }
        t.write("jp191-owner",token+" bt:01:02:03:04:05:88\n");
        check(Pcm4acWirelessFix.jp22Lost(t.device)==null);
        t.write("jp191-owner",owned);
        for(int n=0;n<5;n++){
            int before=t.requests,rep=t.repairs;
            t.page=54;
            t.enter();
            String event="23 2 "+System.currentTimeMillis()+" 1 1\n";
            if(n!=0)t.write("jp21-main",event);
            Pcm4acWirelessFix task=t.release();
            check(t.requests==before);
            if(n==1)t.write("jp21-main",event.replace(" 1 1"," 1 2"));
            if(n==2)t.page=2;
            t.next(task);
            check(t.repairs==rep+(n>=3?1:0));
            if(n>=3){
                if(n==3)t.write("jp191-hold","1");
                t.next(task);
                if(n==3)Files.delete(Paths.get("run/jp191-hold"));
                else t.next(task);
            }
            check(t.requests==before+(n==4?1:0) && Pcm4acWirelessFix.jp19Pending==null);
            System.out.println("PASS lost-control case "+n);
        }
    }
}
