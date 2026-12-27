package local.pcm4;
import java.io.*;
import java.lang.reflect.*;
import java.util.*;
import de.audi.atip.storage.IStorageAccess;
public final class Pcm4acSettingsTest {
    static final class DB implements InvocationHandler {
        Map<Integer,Integer> memory=new HashMap<Integer,Integer>(),disk=new HashMap<Integer,Integer>();int writes,flushes;boolean reject,failFlush;
        public Object invoke(Object proxy,Method m,Object[] a)throws Throwable {
            if(m.getName().equals("getInt")){check(((Integer)a[0]).intValue()==Pcm4acSettings.NS);Integer v=memory.get(a[1]);return v==null?a[2]:v;}
            if(m.getName().equals("setInt")){check(((Integer)a[0]).intValue()==Pcm4acSettings.NS);writes++;if(!reject)memory.put((Integer)a[1],(Integer)a[2]);return null;}
            if(m.getName().equals("flush")){flushes++;if(failFlush)throw new IllegalStateException("flush failed");disk=new HashMap<Integer,Integer>(memory);return null;}
            throw new UnsupportedOperationException(m.getName());
        }
        IStorageAccess store(){return (IStorageAccess)Proxy.newProxyInstance(getClass().getClassLoader(),new Class[]{IStorageAccess.class},this);}
        Pcm4acSettings.Flusher provider(){return new Pcm4acSettings.Flusher(){public void flush(){flushes++;if(failFlush)throw new IllegalStateException("flush failed");disk=new HashMap<Integer,Integer>(memory);}};}
        DB restart(){DB n=new DB();n.memory=new HashMap<Integer,Integer>(disk);n.disk=new HashMap<Integer,Integer>(disk);return n;}
    }
    static void check(boolean value){if(!value)throw new AssertionError();}
    interface Attempt{void run()throws Exception;}
    static void fails(Attempt a)throws Exception{try{a.run();throw new AssertionError("failure expected");}catch(IOException okay){}catch(IllegalStateException okay){}}
    public static void main(String[] args)throws Exception{
        File root=new File(args[0]);check(root.mkdirs());String base=root.getPath()+"/",prefix=base+"ram-";
        final DB db=new DB();final Pcm4acSettings.Engine test=new Pcm4acSettings.Engine(db.store(),db.provider(),base,prefix,false);
        test.boot();check(db.writes==0&&db.flushes==0);
        DB initial=new DB();
        Pcm4acSettings.Engine firstBoot=new Pcm4acSettings.Engine(initial.store(),initial.provider(),base,base+"initial-",true);
        firstBoot.boot();check(initial.writes==0);
        File initialize=new File(base+"initialize-settings");check(initialize.createNewFile());
        firstBoot.boot();check(initial.writes==1&&initial.flushes==1);
        check((initial.memory.get(Pcm4acSettings.PROFILE_KEY).intValue()&Pcm4acSettings.OVERRIDE_ON)!=0);
        firstBoot.boot();check(initial.writes==1);check(initialize.delete());
        int probe=Pcm4acSettings.PROBE_TAG|1234;
        check(test.command("probe-write",Integer.toString(probe)).startsWith("OK"));check(db.writes==1&&db.flushes==1);
        DB after=db.restart();new Pcm4acSettings.Engine(after.store(),after.provider(),base,prefix,false).command("probe-read",Integer.toString(probe));
        fails(new Attempt(){public void run()throws Exception{test.command("migrate","");}});
        check(!new File(prefix+"settings-a").exists()&&!new File(prefix+"settings-b").exists());
        Pcm4acSettings.write(base+"cluster-view","map-only\n");Pcm4acSettings.write(base+"speed-limit","on\n");Pcm4acSettings.write(base+"turn-card-placement","top\n");
        Pcm4acSettings.Engine live=new Pcm4acSettings.Engine(db.store(),db.provider(),base,prefix,true);live.boot();check(db.writes==1);
        check(live.command("migrate","").equals("OK migrated profile=389"));check(db.memory.get(Pcm4acSettings.PROFILE_KEY)==(Pcm4acSettings.TAG|389));
        check(Pcm4acSettings.read(prefix+"settings-b",96).contains("\n389\n"));
        live.command("setting","cluster-eta-off");check(db.memory.get(Pcm4acSettings.PROFILE_KEY)==(Pcm4acSettings.TAG|421));
        String before=Pcm4acSettings.read(prefix+"settings-a",96);int writes=db.writes;
        fails(new Attempt(){public void run()throws Exception{test.command("probe-write","123");}});check(db.writes==writes);
        db.failFlush=true;final Pcm4acSettings.Engine liveRef=live;
        fails(new Attempt(){public void run()throws Exception{liveRef.command("setting","cluster-speed-off");}});
        check(Pcm4acSettings.read(prefix+"settings-a",96).equals(before));db.failFlush=false;
        after=db.restart();Pcm4acSettings.Engine reboot=new Pcm4acSettings.Engine(after.store(),after.provider(),base,prefix,true);reboot.boot();
        check(Pcm4acSettings.read(prefix+"settings-b",96).startsWith("PCM4DB1\n3\n421\n"));
        reboot.command("setting","override-off");check(after.memory.get(Pcm4acSettings.PROFILE_KEY)==(Pcm4acSettings.TAG|165));
        reboot.command("setting","override-on");check(after.memory.get(Pcm4acSettings.PROFILE_KEY)==(Pcm4acSettings.TAG|421));
        for(int p=0;p<512;p++)if(Pcm4acSettings.valid(p)){
            String[] names={"override-on","override-off","cluster-card","cluster-map","cluster-instruction","cluster-speed-on","cluster-speed-off","cluster-eta-on","cluster-eta-off","cluster-turn-auto","cluster-turn-left","cluster-turn-top","cluster-turn-right"};
            for(String n:names)check(Pcm4acSettings.valid(Pcm4acSettings.change(p,n)));
        }
        final DB occupied=new DB();occupied.memory.put(Pcm4acSettings.PROBE_KEY,7);
        final Pcm4acSettings.Engine clash=new Pcm4acSettings.Engine(occupied.store(),occupied.provider(),base,prefix,false);
        fails(new Attempt(){public void run()throws Exception{clash.command("probe-write",Integer.toString(Pcm4acSettings.PROBE_TAG|5));}});check(occupied.writes==0);
        final DB refused=new DB();refused.reject=true;final Pcm4acSettings.Engine bad=new Pcm4acSettings.Engine(refused.store(),refused.provider(),base,prefix,false);
        fails(new Attempt(){public void run()throws Exception{bad.command("probe-write",Integer.toString(Pcm4acSettings.PROBE_TAG|5));}});
        check(Pcm4acSettings.split("a\nb\n").length==3);
        Constructor<?> constructor=Pcm4acSettings.class.getDeclaredConstructor(Pcm4acSettings.Engine.class);constructor.setAccessible(true);
        Field running=Pcm4acSettings.class.getDeclaredField("running");running.setAccessible(true);
        Object uiWorker=constructor.newInstance(live);running.set(null,uiWorker);
        try {
            int beforeUi=db.writes;
            check(!Pcm4acSettings.selectFromUi("unknown-action"));
            check(Pcm4acSettings.selectFromUi("override-off"));
            check(!Pcm4acSettings.selectFromUi("override-on"));
            Field pending=Pcm4acSettings.class.getDeclaredField("uiPending");pending.setAccessible(true);
            check(pending.get(uiWorker).equals("override-off")&&db.writes==beforeUi);
        } finally {running.set(null,null);}
        System.out.println("PASS: settings DB isolation, test/full separation, migration, independent settings, restart persistence model, flush/readback failures, occupied keys, double-slot sequences and all 216 profiles");
    }
}
