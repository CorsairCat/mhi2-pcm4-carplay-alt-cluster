package local.pcm4;
import static local.pcm4.ScreenReplay.*;
import java.nio.file.*;
import de.audi.app.terminalmode.device.*;
import de.audi.app.terminalmode.SmartphoneManager;
import de.audi.atip.sysconfig.ICoreSysConfig;

/** Change the observed Lastmode on either side of the delayed resource request.
 * No actual app switch, camera, audio or phone is part of this fixture. */
public final class JPUserSelection {
    public static void main(String[] args)throws Exception {
        ScreenCycles t=new ScreenCycles();
        check(ICoreSysConfig.APPLICATION_ID_MEDIA==2);
        check(ICoreSysConfig.APPLICATION_ID_TERMINALMODE==43);
        check(ICoreSysConfig.APPLICATION_ID_MYSCREEN==54);
        t.setup();
        Pcm4acWirelessFix.jp21Path="run/jp21-main";
        for(boolean usb:new boolean[]{false,true}){
            if(usb){
                t.write("ipod0","");t.write("jp15-ready","jp971-public-v2\n");
                t.device=new TMDevice(new TMDeviceID("USB1",SmartphoneManager.SmartphoneType.CARPLAY));
            }
            for(boolean after:new boolean[]{false,true}){
                t.page=ICoreSysConfig.APPLICATION_ID_MYSCREEN;
                t.enter();
                t.write("jp21-main","23 2 "+System.currentTimeMillis()+(usb?" 0 1\n":" 1 1\n"));
                int repairs=t.repairs;
                Pcm4acWirelessFix job=t.release();
                int requests=t.requests;
                if(after)t.next(job);
                t.page=ICoreSysConfig.APPLICATION_ID_MEDIA;
                t.next(job);
                check(t.requests==requests && t.repairs==repairs+(after?1:0) && Pcm4acWirelessFix.jp19Pending==null);
                t.page=ICoreSysConfig.APPLICATION_ID_TERMINALMODE;
                job.run();
                check(t.requests==requests && t.repairs==repairs+(after?1:0));
                System.out.println("PASS MEDIA usb="+usb+" after="+after);
            }
            if(usb) for(boolean after:new boolean[]{false,true}){
                t.page=ICoreSysConfig.APPLICATION_ID_MYSCREEN;
                t.enter();
                t.write("jp21-main","23 2 "+System.currentTimeMillis()+" 0 1\n");
                int repairs=t.repairs;
                Pcm4acWirelessFix job=t.release();
                int requests=t.requests;
                if(after)t.next(job);
                Files.move(Paths.get("run/ipod0"),Paths.get("run/ipod1"));
                t.next(job);
                check(t.requests==requests && t.repairs==repairs+(after?1:0) && Pcm4acWirelessFix.jp19Pending==null);
                Files.move(Paths.get("run/ipod1"),Paths.get("run/ipod0"));
                job.run();
                check(t.requests==requests && t.repairs==repairs+(after?1:0));
                System.out.println("PASS SLOT after="+after);
            }
        }
    }
}
