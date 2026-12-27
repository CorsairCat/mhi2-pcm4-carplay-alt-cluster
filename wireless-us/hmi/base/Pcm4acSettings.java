package local.pcm4;

import java.io.*;
import de.audi.atip.storage.IStorageAccess;
import de.audi.tghu.storage.Pcm4acFlush;

/** Settings store only. Attaches to the live factory service; never starts another DSI
 * client/JVM to access the database. All database work is outside the HMI thread. */
public final class Pcm4acSettings implements Runnable {
    static final int NS=20547, PROFILE_KEY=1295253505, PROBE_KEY=1295253506;
    static final int MISSING=Integer.MIN_VALUE, TAG=0x50430000, PROBE_TAG=0x60340000;
    static final int OVERRIDE_ON=256;
    /* 0.4.3 cluster profile: its own key, so the main profile format (and a
     * downgrade to 0.4.2, which never reads this key) is unchanged. Value
     * CLUSTER_TAG|0 standard, CLUSTER_TAG|1 cayenne. Published for the hook
     * and renderer as CLUSTER_FILE in the exact form they parse. */
    static final int CLUSTER_KEY=1295253507, CLUSTER_TAG=0x434C0000;
    static String CLUSTER_FILE="/tmp/pcm4-cluster-profile";
    private static volatile int uiCluster=-1;
    public interface Flusher { void flush(); }
    static final String BASE="/mnt/app/root/pcm4-projection/";
    private static Pcm4acSettings running;
    private static volatile int uiProfile=-1;
    private static volatile String uiResult="Database not loaded";
    public interface UiListener { void changed(); }
    private static UiListener uiListener;
    public static synchronized void observe(UiListener listener) {uiListener=listener;}
    public static synchronized void unobserve(UiListener listener) {if(uiListener==listener)uiListener=null;}
    private static void notifyUi() {
        UiListener listener;synchronized(Pcm4acSettings.class){listener=uiListener;}
        if(listener!=null)try{listener.changed();}catch(Throwable ignored) { }
    }
    public static synchronized boolean uiBusy() {return running!=null && (running.uiBusy || running.uiPending!=null);}
    private String uiPending;
    private boolean uiBusy;
    public static int currentProfile(){return uiProfile;}
    public static String currentResult(){return uiResult;}
    /** -1 unknown, 0 standard, 1 cayenne. */
    public static int currentCluster(){return uiCluster;}
    static boolean clusterAction(String action) {
        return "cluster-profile-standard".equals(action) || "cluster-profile-cayenne".equals(action);
    }
    /** Single bounded request, consumed by the existing DB worker, never UI I/O. */
    public static synchronized boolean selectFromUi(String action) {
        if(running==null || !running.engine.full || running.uiBusy || running.uiPending!=null)return false;
        try {if(!"migrate".equals(action) && !clusterAction(action))change(0,action);}catch(IOException bad){return false;}
        running.uiPending=action;uiResult="Saving settings...";return true;
    }
    private final Engine engine;
    private final String mode;
    private final String session=Long.toString(System.currentTimeMillis());
    private String lastNonce="";
    private Pcm4acSettings(Engine engine) { this.engine=engine;this.mode=engine.full?"full\n":"java-test\n"; }
    public static synchronized void attach(IStorageAccess store,final Object provider) {
        if(running!=null || store==null || provider==null)return;
        try {
            String mode=read(BASE+"settings-enabled",32);
            if(!"java-test\n".equals(mode) && !"full\n".equals(mode))return;
            Flusher flush=new Flusher(){public void flush(){Pcm4acFlush.flush(provider);}};
            Pcm4acSettings next=new Pcm4acSettings(new Engine(store,flush,BASE,"/tmp/pcm4-db-","full\n".equals(mode)));
            Thread worker=new Thread(next,"pcm4ac-settings-db");worker.setDaemon(true);
            running=next;
            try {worker.start();} catch(Throwable failure) {running=null;}
        } catch(Throwable ignored) { }
    }
    static String read(String path,int limit) throws IOException {
        FileInputStream in=null;
        try {
            in=new FileInputStream(path);byte[] bytes=new byte[limit+1];int total=0,n;
            while(total<bytes.length && (n=in.read(bytes,total,bytes.length-total))>0)total+=n;
            if(total>limit)throw new IOException("oversized file");
            return new String(bytes,0,total,"US-ASCII");
        } finally {if(in!=null)in.close();}
    }
    static void write(String path,String value) throws IOException {
        FileOutputStream out=null;
        try {out=new FileOutputStream(path);out.write(value.getBytes("US-ASCII"));}
        finally {if(out!=null)out.close();}
    }
    static boolean valid(int p) {return p>=0 && p<512 && (p&3)!=3 && (p&12)!=12 && (p&48)!=48;}
    static int integer(String value) throws IOException {
        if(value.length()==0 || value.length()>10)throw new IOException("invalid integer");
        for(int i=0;i<value.length();i++)if(value.charAt(i)<'0'||value.charAt(i)>'9')throw new IOException("invalid integer");
        try {return Integer.parseInt(value);}catch(NumberFormatException e){throw new IOException("integer range");}
    }
    public void run() {
        // Never replay a request left in shared RAM by a previous HMI process.
        try {String[] old=split(read("/tmp/pcm4-db-request",128));
            if(old.length==6 && "PCM4DBREQ1".equals(old[0]) && integer(old[1])>0)lastNonce=old[1];
        }catch(Throwable ignored) { }
        try {engine.boot();health("ready");notifyUi();}catch(Throwable failure){health("db-unavailable");}
        int attempts=0;long retryAt=0;
        for(;;) {
            try {
                if(!mode.equals(read(engine.base+"settings-enabled",32)))return;
                String selection;
                synchronized(Pcm4acSettings.class){selection=uiPending;if(selection!=null){uiPending=null;uiBusy=true;}}
                if(selection!=null) {
                    try {
                        engine.command("migrate".equals(selection)?"migrate":"setting",selection);
                        uiResult="override-on".equals(selection)?"Saved ON - reconnect CarPlay to apply":
                            "override-off".equals(selection)?"Saved OFF - reconnect CarPlay to apply":
                            clusterAction(selection)?"Saved - reconnect CarPlay to apply":"Settings saved";
                    }
                    catch(Throwable failure){uiResult="ERROR "+failure.getClass().getName();}
                    finally {synchronized(Pcm4acSettings.class){uiBusy=false;}}
                    health(uiResult);notifyUi();
                }
                if(engine.full && !engine.loaded && attempts<15 && System.currentTimeMillis()>=retryAt) {
                    attempts++;retryAt=System.currentTimeMillis()+2000;
                    try {engine.boot();notifyUi();}catch(Throwable ignored){}
                }
                String raw=read("/tmp/pcm4-db-request",128);
                String[] part=split(raw);
                if(part.length==6 && "PCM4DBREQ1".equals(part[0]) && "END1".equals(part[4]) && "".equals(part[5])) {
                    int nonce=integer(part[1]);
                    if(nonce>0 && !part[1].equals(lastNonce)) {
                        lastNonce=part[1];String result;
                        try {result=engine.command(part[2],part[3]);}
                        catch(Throwable failure){result="ERROR "+failure.getClass().getName();}
                        write("/tmp/pcm4-db-response","PCM4DBRESP1\n"+nonce+"\n"+session+"\n"+result+"\nEND1\n");
                        health(result);notifyUi();
                    }
                }
            }catch(Throwable ignored) { }
            try {Thread.sleep(200);}catch(InterruptedException stop){return;}
        }
    }
    private void health(String result) {
        try {write("/tmp/pcm4-db-health","PCM4DBHEALTH1\nsession="+session+"\nfull="+engine.full+"\nresult="+result+"\nEND1\n");}
        catch(Throwable ignored) { }
    }
    static String[] split(String raw) {
        java.util.ArrayList parts=new java.util.ArrayList();int start=0;
        for(int i=0;i<raw.length();i++)if(raw.charAt(i)=='\n'){parts.add(raw.substring(start,i));start=i+1;}
        parts.add(raw.substring(start));return (String[])parts.toArray(new String[parts.size()]);
    }
    static final class Engine {
        private final IStorageAccess store;private final Flusher provider;
        private final String base,prefix;final boolean full;
        private int profile;private boolean loaded;private long sequence;
        Engine(IStorageAccess s,Flusher p,String b,String f,boolean live){
            store=s;provider=p;base=b;prefix=f;full=live;
            sequence=Math.max(slotSequence(f+"settings-a"),slotSequence(f+"settings-b"));
        }
        private long slotSequence(String path) {
            try {String[] v=split(read(path,96));
                if(v.length!=6 || !"PCM4DB1".equals(v[0]) || !"END1".equals(v[4]) || !"".equals(v[5]))return 0;
                int seq=integer(v[1]),p=integer(v[2]),sum=integer(v[3]);
                return seq>0 && valid(p) && (seq^p^1234567)==sum?seq:0;
            }catch(Exception ignored){return 0;}
        }
        void boot() throws Exception {
            try {loadCluster();}catch(Throwable ignored) { }
            int value=store.getInt(NS,PROFILE_KEY,MISSING);
            if(value==MISSING){
                loaded=false;
                // Explicit complete-install flag authorizes initialization on the
                // live OEM storage service at next boot; never another JVM.
                if(full && new File(base+"initialize-settings").isFile())save(legacy());
                return;
            }
            if((value&~511)!=TAG || !valid(value&511))throw new IOException("profile key occupied or malformed");
            profile=value&511;loaded=true;if(full)publish();
        }
        String command(String action,String arg) throws Exception {
            if("status".equals(action)) {
                int v=store.getInt(NS,PROFILE_KEY,MISSING);
                return "OK status profile="+v+" full="+full+" loaded="+loaded;
            }
            if("probe-write".equals(action)) {
                int requested=integer(arg);
                if((requested&~65535)!=PROBE_TAG)throw new IOException("probe tag");
                int old=store.getInt(NS,PROBE_KEY,MISSING);
                if(old!=MISSING && (old&~65535)!=PROBE_TAG)throw new IOException("probe key occupied");
                store.setInt(NS,PROBE_KEY,requested);provider.flush();
                int seen=store.getInt(NS,PROBE_KEY,MISSING);
                if(seen!=requested)throw new IOException("probe readback mismatch");
                return "OK probe-write value="+seen+" flush-requested; restart-read-required";
            }
            if("probe-read".equals(action)) {
                int requested=integer(arg),seen=store.getInt(NS,PROBE_KEY,MISSING);
                if((requested&~65535)!=PROBE_TAG || seen!=requested)throw new IOException("restart readback mismatch");
                return "OK probe-read value="+seen;
            }
            if(!full)throw new IOException("full candidate required");
            if("migrate".equals(action)) {
                int current=store.getInt(NS,PROFILE_KEY,MISSING);
                if(current!=MISSING) {boot();return "OK existing-db profile="+profile;}
                save(legacy());return "OK migrated profile="+profile;
            }
            if("setting".equals(action) && clusterAction(arg)) {
                saveCluster("cluster-profile-cayenne".equals(arg)?1:0);return "OK cluster-profile "+(cluster==1?"cayenne":"standard");
            }
            if("setting".equals(action)) {
                if(!loaded)throw new IOException("migrate first");
                int next=change(profile,arg);save(next);return "OK setting profile="+profile;
            }
            throw new IOException("unknown action");
        }
        private void save(int next) throws Exception {
            if(!valid(next))throw new IOException("profile range");
            int old=store.getInt(NS,PROFILE_KEY,MISSING);
            if(old!=MISSING && ((old&~511)!=TAG || !valid(old&511)))throw new IOException("profile key occupied");
            store.setInt(NS,PROFILE_KEY,TAG|next);provider.flush();
            if(store.getInt(NS,PROFILE_KEY,MISSING)!=(TAG|next))throw new IOException("profile readback mismatch");
            profile=next;loaded=true;publish();
        }
        private void publish() throws IOException {
            if(sequence>=2147483647L)throw new IOException("snapshot sequence exhausted");
            long next=sequence+1;long check=next^(long)profile^1234567L;
            // QNX /tmp is flat shmem: no directories or rename. Always retain
            // one complete older slot while replacing the other.
            write(prefix+((next&1)==0?"settings-a":"settings-b"),"PCM4DB1\n"+next+"\n"+profile+"\n"+check+"\nEND1\n");
            sequence=next;
            uiProfile=profile;uiResult="Settings loaded";
        }
        private int cluster=-1;
        /** Missing key: standard (nothing written). A foreign value: left as it
         * is, standard published. Never throws into boot(). */
        private void loadCluster() throws IOException {
            int value=store.getInt(NS,CLUSTER_KEY,MISSING);
            cluster=value!=MISSING && (value&~1)==CLUSTER_TAG?(value&1):0;
            publishCluster();
        }
        private void saveCluster(int next) throws Exception {
            int old=store.getInt(NS,CLUSTER_KEY,MISSING);
            if(old!=MISSING && (old&~1)!=CLUSTER_TAG)throw new IOException("cluster key occupied");
            store.setInt(NS,CLUSTER_KEY,CLUSTER_TAG|next);provider.flush();
            if(store.getInt(NS,CLUSTER_KEY,MISSING)!=(CLUSTER_TAG|next))throw new IOException("cluster readback mismatch");
            cluster=next;publishCluster();
        }
        private void publishCluster() throws IOException {
            if(full)write(CLUSTER_FILE,"PCM4PROFILE1\ncluster_profile="+(cluster==1?"cayenne":"standard")+"\nEND1\n");
            uiCluster=cluster;
        }
        private int legacy() {
            int p=OVERRIDE_ON;String s=legacyValue("cluster-view");
            if("map-only\n".equals(s))p|=1;else if("card-only\n".equals(s))p|=2;
            s=legacyValue("speed-limit");if("on\n".equals(s))p|=4;else if("off\n".equals(s))p|=8;
            s=legacyValue("arrival-info");if("on\n".equals(s))p|=16;else if("off\n".equals(s))p|=32;
            s=legacyValue("turn-card-placement");if("left\n".equals(s))p|=64;else if("top\n".equals(s))p|=128;else if("right\n".equals(s))p|=192;
            return p;
        }
        private String legacyValue(String name) {try{return read(base+name,32);}catch(IOException ignored){return "";}}
    }
    static int change(int p,String action) throws IOException {
        if("override-on".equals(action))return p|OVERRIDE_ON;
        if("override-off".equals(action))return p&~OVERRIDE_ON;
        if("cluster-card".equals(action))return p&~3;
        if("cluster-map".equals(action))return (p&~3)|1;
        if("cluster-instruction".equals(action))return (p&~3)|2;
        if("cluster-speed-on".equals(action))return (p&~12)|4;
        if("cluster-speed-off".equals(action))return (p&~12)|8;
        if("cluster-eta-on".equals(action))return (p&~48)|16;
        if("cluster-eta-off".equals(action))return (p&~48)|32;
        if("cluster-turn-auto".equals(action))return p&~192;
        if("cluster-turn-left".equals(action))return (p&~192)|64;
        if("cluster-turn-top".equals(action))return (p&~192)|128;
        if("cluster-turn-right".equals(action))return (p&~192)|192;
        throw new IOException("unknown setting");
    }
}
