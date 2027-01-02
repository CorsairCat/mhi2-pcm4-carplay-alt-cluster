package local.pcm4;

import static local.pcm4.ScreenReplay.*;
import java.nio.file.*;
import java.util.*;
import java.util.concurrent.*;
import java.lang.reflect.*;
import de.audi.app.terminalmode.device.*;
import de.audi.app.terminalmode.SmartphoneManager;
import de.audi.app.terminalmode.statemachine.*;
import de.audi.app.terminalmode.smartphone.carplay.CarPlayDSIManager;
import de.audi.app.terminalmode.interapp.HighPriorityResourceTracker;
import de.audi.atip.hmi.model.AbstractModelBank;
import de.audi.atip.log.NullLogChannel;
import de.audi.atip.hmi.event.RunnableEvent;
import de.esolutions.hmi.widgets.core.controllers.AbstractWidget;
import de.audi.atip.base.IFrameworkAccess;
import de.audi.tghu.hmi.core.IHMIServiceCore;

// All fixtures are external to the two unmodified JARs.
public final class ScreenCycles implements InvocationHandler {
    final BlockingQueue<Runnable> queue=new LinkedBlockingQueue<>();
    final String key="01:02:03:04:05:06",media="123 234 1 7 42 700\n";
    final Thread dispatch=Thread.currentThread();
    final TMDevice original=new TMDevice(new TMDeviceID(key,SmartphoneManager.SmartphoneType.CARPLAY));
    TMDevice device=original;
    final TMState state=new TMState();
    int page=54,requests,modes,repairs;
    CarPlayDSIManager manager;
    HighPriorityResourceTracker tracker;
    String stamp(long millis){
        long n=millis%86400000;
        return String.format(Locale.ROOT,"%02d:%02d:%02d.%03d",n/3600000,n/60000%60,n/1000%60,n%1000);
    }
    public Object invoke(Object p,Method m,Object[] a)throws Throwable {
        switch(m.getName()){
        case "getCurrentState": check(Thread.currentThread()==dispatch);return state;
        case "getActiveDevice": return device;
        case "getChoiceModel":
            int k=(Integer)a[0];
            return mock(m.getReturnType(),(q,n,b)->{
                if(n.getName().equals("getValue"))return choices.getOrDefault(k,0);
                if(n.getName().equals("setValue"))choices.put(k,(Integer)b[0]);return null;});
        case "getLastmode":check((int)a[0]==-1);return page;
        case "postEvent":queue.add(((RunnableEvent)a[0]).getRunnable());break;
        case "requestUI":
            check(Thread.currentThread()==dispatch && !rvc && choices.get(3200058)==0 &&
                    !state.isAccessRestricted(Resource.SCREEN) && (int)a[0]==0);
            requests++;break;
        case "requestModeChange":
            modes++;
            if(((Object[])a[0]).length==0 && !rvc && Pcm4acWirelessFix.jp19Pending!=null){
                check(Thread.currentThread()==dispatch && choices.get(3200058)==0);
                Object[] resources=(Object[])a[1];
                check(resources.length==1 && "requestConstraintsChange".equals(a[2]));
                de.audi.app.terminalmode.dsi.IDSIResource r=(de.audi.app.terminalmode.dsi.IDSIResource)resources[0];
                check(r.getDSIResourceId()==2 && r.getDSIResourceOwner()==0 && r.getDSITakeType()==4 &&
                      r.getDSITakeConstraint()==0 && r.getDSIBorrowConstraint()==1 && r.getDSIUnborrowConstraint()==1);
                check(!state.isAccessRestricted(Resource.SCREEN) && state.isResourceOwnerMainUnit(Resource.SCREEN));
                repairs++;
            }
            break;
        }
        if(m.getReturnType().isInterface())return mock(m.getReturnType(),this);
        if(m.getReturnType()==boolean.class)return true;
        return null;
    }
    void write(String f,String s)throws Exception {Files.write(Paths.get("run",f),s.getBytes("US-ASCII"));}
    boolean lost;
    void fresh()throws Exception {if(!lost)write("jp-state",System.currentTimeMillis()+"-234-1 bt:"+key);}
    void setup()throws Exception {
        AbstractModelBank.initLogging(name -> NullLogChannel.getInstance());
        AbstractWidget.setFrameworkAccess((IFrameworkAccess)mock(IFrameworkAccess.class,this));
        AbstractWidget.setHMIService((IHMIServiceCore)mock(IHMIServiceCore.class,this));
        for(String name:new String[]{"listed","wireless"}){
            Field f=Pcm4acWirelessFix.class.getDeclaredField(name);f.setAccessible(true);
            ((Hashtable)f.get(null)).put(key,Boolean.TRUE);
        }
        Files.createDirectory(Paths.get("run"));
        Pcm4acWirelessFix.jp18Dir="run/";Pcm4acWirelessFix.jp18Usb="run/ipod";
        Pcm4acWirelessFix.jp19Hook="run/hook";
        write("active","1");write("session.media",media);fresh();
        tracker=stub(HighPriorityResourceTracker.class);
        set(tracker,"context",this);
        set(tracker,"rvcActive",(InvocationHandler)(p,m,a)->{if(m.getName().equals("accept"))rvc=(Boolean)a[0];return null;});
        manager=stub(CarPlayDSIManager.class);
        set(manager,"context",this);set(manager,"active",true);set(manager,"currentState",new TMState());
        set(manager,"stateHandler",this);set(manager,"logger",NullLogChannel.getInstance());
        set(manager,"carPlayDSIController",this);
        state.setOwnerForResource(Resource.AUDIO_MEDIA,ResourceOwner.DEVICE);
    }
    final String down=" [WRN] [IAPCH] phone TEARDOWN: streams=[110]\n";
    final String up=" [WRN] [IAPCH] phone SETUP: features=[none] streams=[110/-] os=- model=- source=-\n";
    String hook;
    void enter()throws Exception{
        fresh();int before=requests;
        state.setOwnerForResource(Resource.SCREEN,ResourceOwner.DEVICE);
        tracker.processMsg(108);check(rvc);state.setAccessRestricted(Resource.SCREEN,true);
        manager.requestConstraintsChange(state,Resource.SCREEN,true);
        state.setOwnerForResource(Resource.SCREEN,ResourceOwner.MAINUNIT);
        hook=stamp(System.currentTimeMillis())+up+stamp(System.currentTimeMillis())+down;write("hook",hook);check(requests==before);
    }
    Pcm4acWirelessFix release()throws Exception{
        int before=requests;
        tracker.processMsg(107);check(!rvc);
        state.setAccessRestricted(Resource.SCREEN,false);
        manager.requestConstraintsChange(state,Resource.SCREEN,false);
        for(int i=0;i<8;i++)manager.updateState(state);
        check(requests==before+(!lost && device==original?1:0));
        Pcm4acWirelessFix pending=Pcm4acWirelessFix.jp19Pending;check(pending!=null);return pending;
    }
    void next(Pcm4acWirelessFix job)throws Exception{
        Runnable task=queue.poll(6,TimeUnit.SECONDS);
        check(task==job);fresh();task.run();
        System.out.print("requests="+requests+" modes="+modes);
        for(String name:new String[]{"result19","owner19","block19","restricted19","mode19","pass19"}){
            Field f=job.getClass().getDeclaredField(name);f.setAccessible(true);System.out.print(" "+name+"="+f.get(job));}
        System.out.println();
        check(state.isResourceOwnerDevice(Resource.AUDIO_MEDIA));
    }
}
