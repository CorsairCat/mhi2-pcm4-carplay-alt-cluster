import local.pcm4.ProjectionBridge;
import org.dsi.ifc.displaymanagement.DisplayContext;
import de.audi.atip.hmi.view.IDisplayManager;
import de.audi.atip.hmi.view.IDisplayListener;
import java.io.*;
import java.lang.reflect.*;

/** JVM tests against the actual converted Porsche interface, not a fake ABI. */
public final class BridgeTest {
    static volatile int current = 72, lastRaw = -1, calls;
    static volatile IDisplayListener observed;
    static volatile int failReads, injectedFailures;
    static volatile boolean holdReads, readBlocked;
    static final IDisplayListener listener = new IDisplayListener() {
        public void activeContext(int c, int t) { }
    };
    static void require(boolean okay, String text) { if (!okay) throw new AssertionError(text); }
    static void await(int expected, String text) throws Exception {
        long until = System.currentTimeMillis() + 2500;
        while (current != expected && System.currentTimeMillis() < until) Thread.sleep(20);
        require(current == expected, text + ": current=" + current);
    }
    static void marker(File file, String value) throws Exception {
        File temp = new File(file.getPath() + ".writing");
        try (FileOutputStream stream = new FileOutputStream(temp)) { stream.write(value.getBytes("US-ASCII")); }
        require(temp.renameTo(file), "marker rename");
    }
    static String health(File directory) throws Exception {
        return new String(java.nio.file.Files.readAllBytes(new File(directory,"health").toPath()),"US-ASCII");
    }
    public static void main(String[] args) throws Exception {
        File directory = new File(args[0]); directory.mkdirs();
        File ready = new File(directory, "ready"), disable = new File(directory, "disable");
        System.setProperty("pcm4.cluster.context", "900"); // Selected development profile
        System.setProperty("pcm4.cluster.marker", ready.getAbsolutePath());
        System.setProperty("pcm4.cluster.disable", disable.getAbsolutePath());
        System.setProperty("pcm4.cluster.health", new File(directory,"health").getAbsolutePath());
        System.setProperty("pcm4.cluster.gate.settle", "300");
        DisplayContext original=new DisplayContext(72,new int[]{33});
        DisplayContext[] declared=ProjectionBridge.contexts(new DisplayContext[]{original});
        require(ProjectionBridge.projectionDisplayables(900)[0]==60 &&
                ProjectionBridge.projectionDisplayables(72)==null,"private context displayable lookup");
        require(ProjectionBridge.listener(900,listener)!=listener && ProjectionBridge.listener(72,listener)==listener,
                "private context must not send base modulo79 acknowledgement to stock listener");
        require(declared.length==2 && declared[0]==original && declared[1].getId()==900 &&
                declared[1].getDisplayableList().length==1 && declared[1].getDisplayableList()[0]==60,
                "append projection context preserving factory declarations");
        final IDisplayManager[] manager = new IDisplayManager[1];
        manager[0] = (IDisplayManager)Proxy.newProxyInstance(BridgeTest.class.getClassLoader(),
            new Class[] {IDisplayManager.class}, new InvocationHandler() {
                public Object invoke(Object proxy, Method method, Object[] values) {
                    if (method.getName().equals("getCurrentContextID")) {
                        if(holdReads){readBlocked=true;
                            while(holdReads)try{Thread.sleep(10);}catch(InterruptedException e){throw new IllegalStateException(e);}}
                        if(failReads>0){failReads--;injectedFailures++;throw new IllegalStateException("synthetic transient display error");}
                        return Integer.valueOf(current);
                    }
                    if (method.getName().equals("switchContext")) {
                        synchronized (proxy) {
                            int raw = ((Integer)values[0]).intValue();
                            int terminal = ((Integer)values[1]).intValue();
                            // Deliberately non-idempotent remap catches replaying
                            // a mapped context instead of the original request.
                            int mapped = raw == 5 ? 72 : raw == 72 ? 151 : raw;
                            lastRaw = raw; observed = (IDisplayListener)values[2]; calls++;
                            current = ProjectionBridge.select(manager[0],raw,mapped,terminal,observed);
                        }
                    }
                    return null;
                }
            });
        manager[0].switchContext(5,1,listener);
        require(current == 72, "no takeover without heartbeat");
        // 0.6.3 gate: a ready heartbeat must not reach the display manager
        // before the main screen (terminal 0) has been switched and settled.
        marker(ready,"PCM4READY2\n123\n"+System.currentTimeMillis()+"\nEND1\n");
        Thread.sleep(1300);
        require(current == 72, "no display-manager use before the main screen switched");
        require(health(directory).indexOf("gate=waiting-main\n")>=0,"health reports waiting for the main screen");
        require(ready.delete(),"withdraw early heartbeat");
        manager[0].switchContext(40,0,listener);
        require(current == 40, "main screen switch untouched");
        current = 72;
        System.out.println("PASS: watchdog waits for the main screen before using the display manager");
        java.lang.reflect.Method valid=ProjectionBridge.class.getDeclaredMethod("validMarker",new Class[]{File.class});
        valid.setAccessible(true);
        final File recordFile=ready;
        File noMetadata=new File(ready.getPath()) { public long lastModified(){return 0;} };
        marker(recordFile,"PCM4READY2\n123\n"+System.currentTimeMillis()+"\nEND1\n");
        require(((Boolean)valid.invoke(null,new Object[]{noMetadata})).booleanValue(),"embedded heartbeat works with zero metadata");
        await(900,"takeover using READY2");
        marker(recordFile,"PCM4");
        Thread.sleep(650);require(current==900,"partial rewrite retains last complete heartbeat");
        await(72,"partial record cannot extend heartbeat deadline");
        marker(recordFile,"PCM4READY2\n123\n"+(System.currentTimeMillis()-5000)+"\nEND1\n");
        require(!((Boolean)valid.invoke(null,new Object[]{ready})).booleanValue(),"fresh metadata cannot revive stale embedded timestamp");
        marker(recordFile,"PCM4READY2\n123\n"+(System.currentTimeMillis()+60000)+"\nEND1\n");
        require(!((Boolean)valid.invoke(null,new Object[]{noMetadata})).booleanValue(),"future heartbeat rejected");
        marker(recordFile,"PCM4READY2\n123\n"+System.currentTimeMillis()+"\nEND1\nextra");
        require(!((Boolean)valid.invoke(null,new Object[]{noMetadata})).booleanValue(),"trailing data rejected");
        marker(recordFile,"PCM4READY2\n123\n"+System.currentTimeMillis()+"\nEND1\n");
        await(900,"reacquire using READY2");
        try(FileOutputStream stream=new FileOutputStream(disable)){stream.write(1);}
        await(72,"explicit disable bypasses cached heartbeat");require(disable.delete(),"remove disable");
        marker(ready,"PCM4READY1\n1\n1\n"); await(900,"automatic takeover");
        require(lastRaw == 5 && observed == listener, "raw request/listener preserved");
        marker(ready,"PCM4READY1\n1\n1\ntrailing"); await(72,"invalid marker restores");
        require(lastRaw == 5, "must not remap 72 into 151");
        marker(ready,"PCM4READY1\n1\n2\n"); await(900,"reacquire");
        File second = new File(ready.getPath()+".next");
        marker(second,"PCM4READY1\n1\n3\n");
        // Hold the primary slot incomplete across several watchdog polls.
        try (FileOutputStream stream = new FileOutputStream(ready)) {
            stream.write("PCM4".getBytes("US-ASCII"));stream.flush();
            Thread.sleep(650);require(current==900,"complete second slot prevents false release");
        }
        require(ready.delete(),"remove partial primary");
        Thread.sleep(450);require(current==900,"second slot survives absent primary");
        marker(ready,"PCM4READY1\n1\n4\n");require(second.delete(),"withdraw second slot");
        manager[0].switchContext(12,1,listener); await(12,"other page wins");
        Thread.sleep(250); require(current == 12, "watchdog must not steal other page");
        manager[0].switchContext(5,1,listener); await(900,"nav page reacquires");
        current=73;await(900,"different eligible current navigation page reacquires");
        current=77;await(900,"last eligible navigation page reacquires");
        require(lastRaw==5 && observed==listener,"navigation reacquire preserves raw mapping/listener");
        current=12;Thread.sleep(300);require(current==12,"current non-navigation priority must win");
        manager[0].switchContext(12,1,listener);current=73;
        Thread.sleep(300);require(current==73,"latest non-navigation request prevents reacquire");
        manager[0].switchContext(5,1,listener);await(900,"return to requested navigation");
        failReads=2;current=72;
        await(900,"transient display errors must retry without permanent disable");
        require(injectedFailures==2,"both transient errors exercised");
        marker(ready,"PCM4READY1\n1\n5\n");
        try (FileOutputStream stream = new FileOutputStream(disable)) { stream.write(1); }
        await(72,"disable restores"); require(disable.delete(),"delete disable");
        marker(ready,"PCM4READY1\n1\n3\n"); await(900,"reacquire before expiry");
        // A blocked manager cannot be repaired by retrying an exception. Keep
        // evidence of whether the worker reached the call or waits for its lock.
        // Enter while the watchdog sleeps, then make its health report due.
        // Otherwise it can block on this monitor on a non-reporting iteration,
        // leaving the previous observed phase indefinitely (test scheduling).
        java.lang.reflect.Field workerField=ProjectionBridge.class.getDeclaredField("worker");
        workerField.setAccessible(true);
        Thread watchdog=(Thread)workerField.get(null);
        long sleepUntil=System.currentTimeMillis()+2000;
        while(watchdog.getState()!=Thread.State.TIMED_WAITING && System.currentTimeMillis()<sleepUntil)Thread.sleep(1);
        require(watchdog.getState()==Thread.State.TIMED_WAITING,"watchdog sleeping before monitor test");
        synchronized(manager[0]) {
            java.lang.reflect.Field reportField=ProjectionBridge.class.getDeclaredField("lastHealth");
            reportField.setAccessible(true);reportField.setLong(null,0);
            Thread.sleep(1250);
            require(health(directory).indexOf("phase=waiting-manager-lock\n")>=0,"identify blocked manager monitor");
            holdReads=true;readBlocked=false;
        }
        long until=System.currentTimeMillis()+2500;
        try {
            while(!readBlocked && System.currentTimeMillis()<until)Thread.sleep(10);
            require(readBlocked,"exercise blocked context read");
            require(health(directory).indexOf("phase=reading-context\n")>=0,"identify blocked OEM read");
        } finally {holdReads=false;}
        marker(ready,"PCM4READY1\n1\n3\n"); await(900,"recover after bounded test blockage");
        System.out.println("PASS: blocked display-manager monitor/read remain distinguishable without competing takeover threads");
        require(ready.setLastModified(System.currentTimeMillis()-5000),"age heartbeat");
        await(72,"stale heartbeat restores");
        // 0.6.3: idle (no heartbeat, cluster released) never takes the stock monitor.
        Thread.sleep(500);
        synchronized(manager[0]) {
            java.lang.reflect.Field reportField=ProjectionBridge.class.getDeclaredField("lastHealth");
            reportField.setAccessible(true);reportField.setLong(null,0);
            Thread.sleep(1250);
            String idle=health(directory);
            require(idle.indexOf("phase=idle\n")>=0 && idle.indexOf("owned=false\n")>=0,"idle watchdog stays off the display-manager monitor: "+idle);
        }
        System.out.println("PASS: idle watchdog never waits on the display-manager monitor");
        require(ProjectionBridge.select(manager[0],33,33,0,listener) == 33,"other terminal untouched");
        File health=new File(directory,"health");
        byte[] healthBytes=new byte[(int)health.length()];
        try(FileInputStream stream=new FileInputStream(health)){require(stream.read(healthBytes)==healthBytes.length,"read health snapshot");}
        String healthText=new String(healthBytes,"US-ASCII");
        require(healthText.endsWith("END1\n") && healthBytes.length<2048 && healthText.indexOf("requested_raw=")>=0,"bounded HMI health snapshot");
        require(calls >= 7,"expected actual bridge dispatches");
        // A genuine stock use of the configured candidate must win, including
        // subsequent watchdog ticks, rather than being 'restored' away.
        marker(ready,"PCM4READY1\n1\n4\n"); await(900,"ready before collision");
        manager[0].switchContext(900,1,listener);
        Thread.sleep(300); require(current == 900,"stock allocation collision must stop ownership");
        Class<?> patched = Class.forName("de.audi.tghu.fwhmi.porsche.DisplayManagerMIB2PorscheHigh", false,
                                         BridgeTest.class.getClassLoader());
        patched.getDeclaredMethods();
        System.out.println("PASS: real Porsche interface, raw/KDK replay, listener, automatic takeover/restore, page priority, heartbeat/disable");
        System.out.println("PASS: patched Porsche class links under JVM verification without initializing OEM HMI");
    }
}
