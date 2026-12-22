package local.pcm4;
import java.io.*;
import java.lang.reflect.*;
import java.util.*;
import de.audi.atip.storage.IStorageAccess;
public final class Stage6SettingsTest {
    static final class DB implements InvocationHandler {
        Map<Integer,Integer> memory=new HashMap<Integer,Integer>(),disk=new HashMap<Integer,Integer>();int writes,flushes;boolean reject,failFlush;
        public Object invoke(Object proxy,Method m,Object[] a)throws Throwable {
            if(m.getName().equals("getInt")){check(((Integer)a[0]).intValue()==Stage6Settings.NS);Integer v=memory.get(a[1]);return v==null?a[2]:v;}
            if(m.getName().equals("setInt")){check(((Integer)a[0]).intValue()==Stage6Settings.NS);writes++;if(!reject)memory.put((Integer)a[1],(Integer)a[2]);return null;}
            if(m.getName().equals("flush")){flushes++;if(failFlush)throw new IllegalStateException("flush failed");disk=new HashMap<Integer,Integer>(memory);return null;}
            throw new UnsupportedOperationException(m.getName());
        }
        IStorageAccess store(){return (IStorageAccess)Proxy.newProxyInstance(getClass().getClassLoader(),new Class[]{IStorageAccess.class},this);}
        Stage6Settings.Flusher provider(){return new Stage6Settings.Flusher(){public void flush(){flushes++;if(failFlush)throw new IllegalStateException("flush failed");disk=new HashMap<Integer,Integer>(memory);}};}
        DB restart(){DB n=new DB();n.memory=new HashMap<Integer,Integer>(disk);n.disk=new HashMap<Integer,Integer>(disk);return n;}
    }
    static void check(boolean value){if(!value)throw new AssertionError();}
    interface Attempt{void run()throws Exception;}
    static void fails(Attempt a)throws Exception{try{a.run();throw new AssertionError("failure expected");}catch(IOException okay){}catch(IllegalStateException okay){}}
    public static void main(String[] args)throws Exception{
        File root=new File(args[0]);check(root.mkdirs());String base=root.getPath()+"/",prefix=base+"ram-";
        final DB db=new DB();final Stage6Settings.Engine test=new Stage6Settings.Engine(db.store(),db.provider(),base,prefix,false);
        test.boot();check(db.writes==0&&db.flushes==0);
        DB initial=new DB();
        Stage6Settings.Engine firstBoot=new Stage6Settings.Engine(initial.store(),initial.provider(),base,base+"initial-",true);
        firstBoot.boot();check(initial.writes==0);
        File initialize=new File(base+"initialize-settings");check(initialize.createNewFile());
        firstBoot.boot();check(initial.writes==1&&initial.flushes==1);
        check((initial.memory.get(Stage6Settings.PROFILE_KEY).intValue()&Stage6Settings.OVERRIDE_ON)!=0);
        firstBoot.boot();check(initial.writes==1);check(initialize.delete());
        int probe=Stage6Settings.PROBE_TAG|1234;
        check(test.command("probe-write",Integer.toString(probe)).startsWith("OK"));check(db.writes==1&&db.flushes==1);
        DB after=db.restart();new Stage6Settings.Engine(after.store(),after.provider(),base,prefix,false).command("probe-read",Integer.toString(probe));
        fails(new Attempt(){public void run()throws Exception{test.command("migrate","");}});
        check(!new File(prefix+"settings-a").exists()&&!new File(prefix+"settings-b").exists());
        Stage6Settings.write(base+"cluster-view","map-only\n");Stage6Settings.write(base+"speed-limit","on\n");Stage6Settings.write(base+"turn-card-placement","top\n");
        Stage6Settings.Engine live=new Stage6Settings.Engine(db.store(),db.provider(),base,prefix,true);live.boot();check(db.writes==1);
        check(live.command("migrate","").equals("OK migrated profile=389"));check(db.memory.get(Stage6Settings.PROFILE_KEY)==(Stage6Settings.TAG|389));
        check(Stage6Settings.read(prefix+"settings-b",96).contains("\n389\n"));
        live.command("setting","cluster-eta-off");check(db.memory.get(Stage6Settings.PROFILE_KEY)==(Stage6Settings.TAG|421));
        String before=Stage6Settings.read(prefix+"settings-a",96);int writes=db.writes;
        fails(new Attempt(){public void run()throws Exception{test.command("probe-write","123");}});check(db.writes==writes);
        db.failFlush=true;final Stage6Settings.Engine liveRef=live;
        fails(new Attempt(){public void run()throws Exception{liveRef.command("setting","cluster-speed-off");}});
        check(Stage6Settings.read(prefix+"settings-a",96).equals(before));db.failFlush=false;
        after=db.restart();Stage6Settings.Engine reboot=new Stage6Settings.Engine(after.store(),after.provider(),base,prefix,true);reboot.boot();
        check(Stage6Settings.read(prefix+"settings-b",96).startsWith("PCM4DB1\n3\n421\n"));
        reboot.command("setting","override-off");check(after.memory.get(Stage6Settings.PROFILE_KEY)==(Stage6Settings.TAG|165));
        reboot.command("setting","override-on");check(after.memory.get(Stage6Settings.PROFILE_KEY)==(Stage6Settings.TAG|421));
        for(int p=0;p<512;p++)if(Stage6Settings.valid(p)){
            String[] names={"override-on","override-off","cluster-card","cluster-map","cluster-instruction","cluster-speed-on","cluster-speed-off","cluster-eta-on","cluster-eta-off","cluster-turn-auto","cluster-turn-left","cluster-turn-top","cluster-turn-right"};
            for(String n:names)check(Stage6Settings.valid(Stage6Settings.change(p,n)));
        }
        final DB occupied=new DB();occupied.memory.put(Stage6Settings.PROBE_KEY,7);
        final Stage6Settings.Engine clash=new Stage6Settings.Engine(occupied.store(),occupied.provider(),base,prefix,false);
        fails(new Attempt(){public void run()throws Exception{clash.command("probe-write",Integer.toString(Stage6Settings.PROBE_TAG|5));}});check(occupied.writes==0);
        final DB refused=new DB();refused.reject=true;final Stage6Settings.Engine bad=new Stage6Settings.Engine(refused.store(),refused.provider(),base,prefix,false);
        fails(new Attempt(){public void run()throws Exception{bad.command("probe-write",Integer.toString(Stage6Settings.PROBE_TAG|5));}});
        check(Stage6Settings.split("a\nb\n").length==3);
        Constructor<?> constructor=Stage6Settings.class.getDeclaredConstructor(Stage6Settings.Engine.class);constructor.setAccessible(true);
        Field running=Stage6Settings.class.getDeclaredField("running");running.setAccessible(true);
        Object uiWorker=constructor.newInstance(live);running.set(null,uiWorker);
        try {
            int beforeUi=db.writes;
            check(!Stage6Settings.selectFromUi("unknown-action"));
            check(Stage6Settings.selectFromUi("override-off"));
            check(!Stage6Settings.selectFromUi("override-on"));
            Field pending=Stage6Settings.class.getDeclaredField("uiPending");pending.setAccessible(true);
            check(pending.get(uiWorker).equals("override-off")&&db.writes==beforeUi);
        } finally {running.set(null,null);}
        System.out.println("PASS: Stage6 Java DB isolation, test/full separation, migration, independent settings, restart persistence model, flush/readback failures, occupied keys, double-slot sequences and all 216 profiles");
    }
}
