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
    private static String lastFailure = "none";
    private static void health(Request request, int current, String phase) {
        FileOutputStream stream = null;
        try {
            long now = System.currentTimeMillis();
            File file = new File(System.getProperty("pcm4.cluster.health", "/tmp/pcm4-hmi-health.txt"));
            String value = "PCM4HEALTH1\nwall_ms="+now+"\nphase="+phase+
                "\nrequested_raw="+(request==null?-1:request.raw)+
                "\nrequested_mapped="+(request==null?-1:request.mapped)+
                "\ncurrent="+current+"\nready="+ready+"\nstopped="+stopped+
                "\nprimary_stamp="+MARKER.lastModified()+"\nnext_stamp="+NEXT_MARKER.lastModified()+
                "\ndisabled="+DISABLE.exists()+"\nlast_failure="+lastFailure+"\nEND1\n";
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
        if (terminal != TERMINAL || CONTEXT < 0) return mapped;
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
        if (DISABLE.exists()) return false;
        // Native shmem cannot rename: one slot stays complete while the other
        // is replaced. Recheck the first if publication crossed our two reads.
        return validMarker(MARKER) || validMarker(NEXT_MARKER) || validMarker(MARKER);
    }
    private static boolean validMarker(File marker) {
        long stamp = marker.lastModified(), now = System.currentTimeMillis();
        if (stamp <= 0 || now < stamp || now - stamp >= TTL) return false;
        FileInputStream stream = null;
        try {
            stream = new FileInputStream(marker);
            byte[] bytes = new byte[96];
            int count = 0, n;
            while (count < bytes.length && (n = stream.read(bytes, count, bytes.length-count)) > 0) count += n;
            if (stream.read() != -1) return false;
            String value = new String(bytes, 0, count, "US-ASCII");
            if (!value.startsWith("PCM4READY1\n") || !value.endsWith("\n")) return false;
            int split = value.indexOf('\n', 11);
            if (split < 0 || split == value.length()-1) return false;
            String session = value.substring(11, split);
            String frames = value.substring(split+1, value.length()-1);
            if (!decimal(session) || !decimal(frames)) return false;
            return Long.parseLong(session) > 0 && Long.parseLong(frames) > 0;
        } catch (Throwable ignored) { return false; }
        finally { if (stream != null) try { stream.close(); } catch (Throwable ignored) { } }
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
            if (take && navigation(current)) {
                INTERNAL.set(new Integer(CONTEXT));
            } else if (!take && current == CONTEXT) {
                INTERNAL.set(new Integer(-1));
            } else return;
            try {
                // Re-enter using RAW context: Porsche applies KDK exactly once.
                trace("switch requested terminal="+TERMINAL+" raw="+request.raw+" mapped="+request.mapped+" ready="+ready);
                health(request,current,"switching-context");
                request.manager.switchContext(request.raw, TERMINAL, request.listener);
                health(request,current,"reading-switch-result");
                int observed = request.manager.getCurrentContextID(TERMINAL);
                trace("switch readback="+observed);
                health(request,observed,"switch-complete");
            } finally { INTERNAL.set(null); }
        }
    }
    public void run() {
        boolean previous = false;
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
