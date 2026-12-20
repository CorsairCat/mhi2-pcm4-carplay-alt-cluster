package local.pcm4;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import de.audi.atip.hmi.view.IDisplayManager;
import de.audi.atip.hmi.view.IDisplayListener;
import org.dsi.ifc.displaymanagement.DisplayContext;

/** Original Porsche bridge. Disabled unless a reviewed context is configured.
 * Hook runs AFTER KDK mapping but also receives the saved RAW entry context.
 * No disk I/O or display-manager calls occur on the intercepted hook path.
 * Context extension is invoked during stock initialization before DSI declaration.
 */
public final class ProjectionBridge implements Runnable {
    private static final int TERMINAL = 1;
    private static final long TTL = 3000;
    private static final int CONTEXT = contextProperty();
    private static final File MARKER = new File(System.getProperty(
        "pcm4.cluster.marker", "/tmp/pcm4-cluster-ready"));
    private static final File NEXT_MARKER = new File(MARKER.getPath()+".next");
    private static final File DISABLE = new File(System.getProperty(
        "pcm4.cluster.disable", "/tmp/pcm4-cluster-disable"));
    private static final IDisplayListener PROJECTION_LISTENER = new IDisplayListener() {
        public void activeContext(int context, int terminal) { }
    };
    public static IDisplayListener listener(int selected, IDisplayListener original) {
        return CONTEXT > 0 && selected == CONTEXT ? PROJECTION_LISTENER : original;
    }
    private static final ThreadLocal INTERNAL = new ThreadLocal();
    private static volatile Request latest;
    private static volatile boolean ready;
    private static Thread worker;
    private static volatile boolean stopped;
    private static long lastHealth;
    // Only a fully parsed READY2 record can extend this deadline. Failed reads
    // cannot renew it, including when a truncated file gets a fresh mtime.
    private static long lastRecordStamp;
    private static String readinessSource = "none";
    private static String lastFailure = "none";
    // 0.6.3: stay off the stock display-manager monitor until the main
    // screen (terminal 0) has been switched once and settled, and while idle.
    private static final long MAIN_SETTLE_MS = longProperty("pcm4.cluster.gate.settle",5000);
    private static final long GATE_FALLBACK_MS = longProperty("pcm4.cluster.gate.fallback",60000);
    private static long longProperty(String name,long fallback) {
        try { long v=Long.parseLong(System.getProperty(name,""+fallback)); return v>=0 && v<=600000 ? v : fallback; }
        catch (Throwable ignored) { return fallback; }
    }
    private static volatile long mainSeen;
    private static volatile long workerStart;
    private static volatile boolean owned;
    private static String gate = "boot";
    private static void health(Request request, int current, String phase) {
        FileOutputStream stream = null;
        try {
            long now = System.currentTimeMillis();
            File file = new File(System.getProperty("pcm4.cluster.health", "/tmp/pcm4-hmi-health.txt"));
            String value = "PCM4HEALTH1\nwall_ms="+now+"\nphase="+phase+
                "\nrequested_raw="+(request==null?-1:request.raw)+
                "\nrequested_mapped="+(request==null?-1:request.mapped)+
                "\ncurrent="+current+"\nready="+ready+"\nstopped="+stopped+
                "\nreadiness_source="+readinessSource+"\nrecord_stamp="+lastRecordStamp+
                "\nprimary_stamp="+MARKER.lastModified()+"\nnext_stamp="+NEXT_MARKER.lastModified()+
                "\ndisabled="+DISABLE.exists()+"\nlast_failure="+lastFailure+
                "\ngate="+gate+"\nmain_seen="+mainSeen+"\nowned="+owned+"\nEND1\n";
            stream = new FileOutputStream(file, false);
            stream.write(value.getBytes("US-ASCII"));
        } catch (Throwable ignored) { }
        finally { if(stream!=null)try{stream.close();}catch(Throwable ignored){} }
    }

    private static final class Request {
        final IDisplayManager manager;
        final int raw, mapped;
        final IDisplayListener listener;
        Request(IDisplayManager manager, int raw, int mapped, IDisplayListener listener) {
            this.manager = manager; this.raw = raw; this.mapped = mapped; this.listener = listener;
        }
    }
    private ProjectionBridge() { }
    // Called only by our watchdog, never by the intercepted OEM switch path.
    private static void trace(String event) {
        FileOutputStream stream = null;
        try {
            File log = new File(System.getProperty("pcm4.cluster.trace", "/tmp/pcm4-hmi.log"));
            if (log.length() >= 65536) return;
            stream = new FileOutputStream(log, true);
            stream.write((System.currentTimeMillis()+" "+event+"\n").getBytes("US-ASCII"));
        } catch (Throwable ignored) { }
        finally { if (stream != null) try { stream.close(); } catch (Throwable ignored) { } }
    }
    private static int contextProperty() {
        try {
            int context = Integer.parseInt(System.getProperty("pcm4.cluster.context", "-1"));
            // Profile allocation is external. Reject common stock range outright.
            return context > 255 && context <= 65535 ? context : -1;
        } catch (Throwable ignored) { return -1; }
    }
    public static int[] projectionDisplayables(int context) {
        return CONTEXT > 0 && !stopped && context == CONTEXT ? new int[] {60} : null;
    }
    /** Called from patched defineContexts before stock initDSI declares them.
     * Return the factory array unchanged on collision, with takeover disabled. */
    public static DisplayContext[] contexts(DisplayContext[] stock) {
        if (CONTEXT < 0 || stock == null || stopped) return stock;
        for (int i=0;i<stock.length;i++) {
            if (stock[i] != null && stock[i].getId() == CONTEXT) {
                stopped=true; ready=false; return stock;
            }
        }
        DisplayContext[] result=new DisplayContext[stock.length+1];
        System.arraycopy(stock,0,result,0,stock.length);
        result[stock.length]=new DisplayContext(CONTEXT,new int[] {60});
        return result;
    }
    private static boolean navigation(int context) { return context >= 72 && context <= 77; }
    /** Cluster map zoom (A21 r3): Alt Screen configured, marker fresh, no
     * collision stop, cluster on a navigation page. Until 0.6.2 this was
     * injected by PatchClusterZoom; 0.6.3 builds the bridge from this source. */
    public static boolean pcm4ClusterOwned() {
        Request request = latest;
        return CONTEXT > 0 && !stopped && ready && request != null && navigation(request.mapped);
    }
    private static synchronized void startWorker() {
        if (worker != null || CONTEXT < 0 || stopped) return;
        worker = new Thread(new ProjectionBridge(), "PCM4-projection-watchdog");
        worker.setDaemon(true);
        try { worker.start(); }
        catch (Throwable ignored) { worker = null; ready = false; }
    }
    /** Called under the synchronized Porsche display-manager method. */
    public static int select(IDisplayManager dm, int raw, int mapped,
                             int terminal, IDisplayListener listener) {
        if (terminal != TERMINAL) {
            if (mainSeen == 0 && terminal == 0) mainSeen = System.currentTimeMillis();
            return mapped;
        }
        if (CONTEXT < 0) return mapped;
        Integer forced = (Integer) INTERNAL.get();
        if (forced != null) return forced.intValue() < 0 ? mapped : forced.intValue();
        // A stock request using our projection context signals an allocation
        // collision. Stop claiming it; retain the prior actual stock request.
        if (mapped == CONTEXT) { ready = false; stopped = true; latest = null; return mapped; }
        latest = new Request(dm, raw, mapped, listener);
        startWorker();
        return ready && navigation(mapped) ? CONTEXT : mapped;
    }
    private static boolean freshMarker() {
        if (DISABLE.exists()) { lastRecordStamp=0; readinessSource="disabled"; return false; }
        // READY1 remains readable for the unchanged Stage5 recovery payload.
        if(validMarker(MARKER) || validMarker(NEXT_MARKER) || validMarker(MARKER))return true;
        // A single-file truncate/rewrite can cross a read. Hold only until the
        // last complete embedded timestamp expires; never refresh on failure.
        if(freshStamp(lastRecordStamp,System.currentTimeMillis())) {
            readinessSource="last-complete-record";return true;
        }
        readinessSource="none";return false;
    }
    private static boolean validMarker(File marker) {
        long stamp = marker.lastModified(), now = System.currentTimeMillis();
        FileInputStream stream = null;
        try {
            stream = new FileInputStream(marker);
            byte[] bytes = new byte[96];
            int count = 0, n;
            while (count < bytes.length && (n = stream.read(bytes, count, bytes.length-count)) > 0) count += n;
            if (stream.read() != -1) return false;
            String value = new String(bytes, 0, count, "US-ASCII");
            if(value.startsWith("PCM4READY2\n")) {
                int split=value.indexOf('\n',11),end=value.indexOf('\n',split+1);
                if(split<0 || end<0 || !value.substring(end).equals("\nEND1\n"))return false;
                String pid=value.substring(11,split),clock=value.substring(split+1,end);
                if(!decimal(pid) || !decimal(clock) || Long.parseLong(pid)<=1)return false;
                long embedded=Long.parseLong(clock);
                // An embedded heartbeat must be fresh even if truncation or a
                // failed write updated metadata. Mtime alone cannot renew it.
                if(!freshStamp(embedded,now))return false;
                lastRecordStamp=embedded;
                readinessSource=freshStamp(stamp,now)?"metadata-and-record":"record-fallback";
                return true;
            }
            if (!freshStamp(stamp,now) || !value.startsWith("PCM4READY1\n") || !value.endsWith("\n")) return false;
            int split = value.indexOf('\n', 11);
            if (split < 0 || split == value.length()-1) return false;
            String session = value.substring(11, split);
            String frames = value.substring(split+1, value.length()-1);
            if (!decimal(session) || !decimal(frames)) return false;
            boolean valid=Long.parseLong(session)>0 && Long.parseLong(frames)>0;
            if(valid)readinessSource="legacy-metadata";
            return valid;
        } catch (Throwable ignored) { return false; }
        finally { if (stream != null) try { stream.close(); } catch (Throwable ignored) { } }
    }
    private static boolean freshStamp(long stamp,long now) {
        return stamp>0 && now>=stamp && now-stamp<TTL;
    }
    private static boolean decimal(String text) {
        if (text.length() == 0 || text.length() > 19) return false;
        for (int i=0; i<text.length(); i++) if (text.charAt(i) < '0' || text.charAt(i) > '9') return false;
        return true;
    }
    private static void reconcile() {
        Request request = latest;
        long now = System.currentTimeMillis();
        boolean report = now < lastHealth || now-lastHealth >= 1000;
        if (!gateOpen(now)) { if (report) { lastHealth=now; health(request,-1,"gate-"+gate); } return; }
        // Idle (no CarPlay heartbeat, cluster not ours): nothing to do, so
        // never touch the stock display-manager monitor.
        if (!ready && !owned) { gate="idle"; if (report) { lastHealth=now; health(request,-1,"idle"); } return; }
        if (report) { lastHealth=now; health(request,-1,"waiting-manager-lock"); }
        if (request == null) return;
        // Same monitor as the stock synchronized switchContext method. Re-read
        // the request under it so a newer stock page cannot be overwritten.
        synchronized (request.manager) {
            if (request != latest) return;
            if (report) health(request,-1,"reading-context");
            int current = request.manager.getCurrentContextID(TERMINAL);
            if (report) health(request,current,"observed");
            boolean take = ready && navigation(request.mapped);
            // Audi permits reacquisition from any eligible navigation page.
            // Preserve Porsche raw/KDK replay and the newest page's listener.
            if (current == CONTEXT) owned = true;
            if (take && navigation(current)) {
                INTERNAL.set(new Integer(CONTEXT));
            } else if (!take && current == CONTEXT) {
                INTERNAL.set(new Integer(-1));
            } else { if (current != CONTEXT) owned = false; return; }
            try {
                // Re-enter using RAW context: Porsche applies KDK exactly once.
                trace("switch requested terminal="+TERMINAL+" raw="+request.raw+" mapped="+request.mapped+" ready="+ready);
                health(request,current,"switching-context");
                request.manager.switchContext(request.raw, TERMINAL, request.listener);
                health(request,current,"reading-switch-result");
                int observed = request.manager.getCurrentContextID(TERMINAL);
                owned = observed == CONTEXT || take;
                trace("switch readback="+observed);
                health(request,observed,"switch-complete");
            } finally { INTERNAL.set(null); }
        }
    }
    private static boolean gateOpen(long now) {
        if (gate.equals("open") || gate.equals("idle")) { gate = "open"; return true; }
        long seen = mainSeen;
        if (seen > 0 && now >= seen && now-seen >= MAIN_SETTLE_MS) { gate="open"; trace("gate open main_seen="+seen); return true; }
        if (now >= workerStart && now-workerStart >= GATE_FALLBACK_MS) { gate="open"; trace("gate open fallback"); return true; }
        gate = seen > 0 ? "main-settling" : "waiting-main";
        return false;
    }
    public void run() {
        boolean previous = false;
        workerStart = System.currentTimeMillis();
        trace("watchdog started context="+CONTEXT+" terminal="+TERMINAL);
        for (;;) {
            try {
                ready = !stopped && freshMarker();
                if (ready != previous) { trace("readiness="+ready); previous=ready; }
                reconcile();
                Thread.sleep(200);
            } catch (InterruptedException ignored) {
                stopped = true; ready = false;
            } catch (Throwable ignored) {
                lastFailure=ignored.getClass().getName();
                trace("watchdog exception="+ignored.getClass().getName());
                // Like Audi, retry bridge failures. Collision and explicit
                // interruption still latch stopped; never clear that guard.
                ready = false;
                try { Thread.sleep(500); } catch (InterruptedException stop) { stopped = true; }
            }
        }
    }
}
