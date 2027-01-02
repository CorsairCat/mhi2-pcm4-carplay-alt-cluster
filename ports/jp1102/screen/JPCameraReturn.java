package local.pcm4;
import static local.pcm4.ScreenReplay.*;
import java.nio.file.*;
import de.audi.app.terminalmode.*;
import de.audi.app.terminalmode.device.*;
public final class JPCameraReturn {
    public static void main(String[] args)throws Exception {
        // Yield to OEM on a stale device, another USB port, or an expired budget.
        check(Pcm4acWirelessFix.jp22Grace(14000,0,1,1,'0',"USB0")==2000);
        check(Pcm4acWirelessFix.jp22Grace(24999,5,1,1,'0',"USB0")==1);
        check(Pcm4acWirelessFix.jp22Grace(25000,5,1,1,'0',"USB0")==0);
        check(Pcm4acWirelessFix.jp22Grace(14000,6,1,1,'0',"USB0")==0);
        check(Pcm4acWirelessFix.jp22Grace(14000,0,1,2,'0',"USB0")==0);
        check(Pcm4acWirelessFix.jp22Grace(14000,0,1,1,'0',"USB1")==0);
        check(Pcm4acWirelessFix.jp22Grace(14000,0,1,1,'0',null)==0);
        ScreenCycles t=new ScreenCycles();
        t.setup();
        Pcm4acWirelessFix.jp21Path="run/jp21-main";
        for (int i=0;i<2;i++){
            boolean usb=i==1;
            if(usb){
                t.write("ipod0","");t.write("jp15-ready","jp971-public-v2\n");
                t.device=new TMDevice(new TMDeviceID("USB1",SmartphoneManager.SmartphoneType.CARPLAY));
                check(Pcm4acWirelessFix.jp21USB(t.device));
            }
            String prefix="23 2 ",suffix=usb?" 0 1\n":" 1 1\n";
            for(int k=0;k<3;k++){
                int old=t.requests,rep=t.repairs;
                t.enter();
                String signal=prefix+System.currentTimeMillis()+suffix;
                t.write("jp21-main",signal);
                Pcm4acWirelessFix task=t.release();
                int primary=old+(usb?0:1);
                check(t.requests==primary);
                if(k==0) t.write("jp21-main",signal.replace(" 1\n"," 2\n"));
                t.next(task);
                check(t.repairs==rep+(k==0?0:1));
                if(k!=0){
                    if(k==1) t.write("jp21-main",signal.replace("23 2 ","23 3 "));
                    t.next(task);
                    if(k==2)t.next(task);
                }
                check(t.requests==primary+(k==2?1:0) && Pcm4acWirelessFix.jp19Pending==null);
            }
            check(Pcm4acWirelessFix.jp21Evidence(prefix+"57500"+suffix,usb,57000,83000)==1);
            check(Pcm4acWirelessFix.jp21Evidence(prefix+"57010"+suffix,!usb,57000,83000)==0);
            check(Pcm4acWirelessFix.jp21Evidence(prefix+"55000"+suffix,usb,57000,83000)==0);
            check(Pcm4acWirelessFix.jp21Evidence(prefix+"58000"+suffix.trim(),usb,57000,83000)==0);
        }
        t.write("ipod1","");check(!Pcm4acWirelessFix.jp21USB(t.device));
        System.out.println("PASS R22 both paths, SETUP, swapped receipt, sustained 110 loss, malformed, stale, two USB nodes");
    }
}
