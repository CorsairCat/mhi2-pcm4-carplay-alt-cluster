package local.pcm4;

import de.audi.app.terminalmode.NaviAppHandler;
import de.audi.app.terminalmode.statemachine.Application;
import de.audi.app.terminalmode.statemachine.IStateHandler;
import de.audi.app.terminalmode.statemachine.TMState;
import de.audi.atip.interapp.NaviService;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;

/**
 * 0.8.5: built-in route guidance while CarPlay owns navigation, for the
 * "CarPlay before navigation" start-up order only.
 *
 * Stock stops the built-in route guidance when CarPlay navigation takes over
 * (StateHandlerImpl: Navi MU/Nobody -> Device runs StopNaviRouteGuidance). With
 * the stock start-up order the navigation app is always up before CarPlay, so
 * that stop always reaches it. With CarPlay started before navigation, a route
 * that navigation resumes at start-up can become active after CarPlay already
 * owns navigation (or the stop ran before navigation registered and did
 * nothing), and both would guide. Here, when the built-in route guidance is
 * reported active while the CarPlay app says the device owns navigation, the
 * stock NaviAppHandler.stopRouteGuidance() is called, as stock would have.
 *
 * Inputs (hooks, PatchNavi): StateHandlerImpl's constructor (the CarPlay app's
 * state), NaviAppHandler.updateRgActive (route guidance on/off) and the
 * navigation service arriving (NaviAppHandler$1.addingService). Off unless
 * startup-before-navi.enabled exists. At most MAX_STOPS per boot. The stop runs
 * on its own thread, never inside the navigation callback. Never throws.
 */
public final class Pcm4acNaviGuard {
    static File enabledFile = new File("/mnt/persist/pcm4-wireless/startup-before-navi.enabled");
    private static final File LOG = new File("/tmp/pcm4-navi-guard.log");
    private static final long LIMIT = 8192L;
    static final int MAX_STOPS = 3;

    private static volatile IStateHandler handler;
    private static int stops;
    private static int checked;
    private static Boolean enabled;

    private Pcm4acNaviGuard() { }

    /** Exit of the stock StateHandlerImpl constructor. */
    public static void handler(Object stateHandler) {
        try {
            if (stateHandler instanceof IStateHandler) handler = (IStateHandler) stateHandler;
        } catch (Throwable ignored) {
            // Stock keeps working without the guard.
        }
    }

    /** Entry of the stock NaviAppHandler.updateRgActive(boolean). */
    public static void routeGuidance(NaviAppHandler navi, boolean active) {
        if (navi != null) check(new Stop(navi), active, "route guidance on");
    }

    /** Exit of the stock NaviAppHandler$1.addingService: the navigation service arrived. */
    public static void serviceAdded(NaviAppHandler navi, Object service) {
        try {
            if (navi != null && service instanceof NaviService) {
                check(new Stop(navi), ((NaviService) service).getRgActiveStatus(), "navigation service added");
            }
        } catch (Throwable ignored) {
            // Stock keeps working without the guard.
        }
    }

    static boolean deviceOwnsNavi(IStateHandler h) {
        if (h == null) return false;
        TMState state = h.getCurrentState();
        return state != null && state.isAppOwnerDevice(Application.NAVI);
    }

    private static synchronized boolean enabled() {
        if (enabled == null) enabled = Boolean.valueOf(enabledFile.isFile());
        return enabled.booleanValue();
    }

    /** Test hook: forget the cached switch and the counters. */
    static synchronized void reset() {
        enabled = null;
        stops = 0;
        checked = 0;
        handler = null;
    }

    /** Test hook: the state handler as the constructor hook would record it. */
    static void handlerForTest(IStateHandler h) {
        handler = h;
    }

    static synchronized int stops() {
        return stops;
    }

    /** The stock stop, on the guard's own thread. */
    private static final class Stop implements Runnable {
        private final NaviAppHandler navi;

        Stop(NaviAppHandler navi) {
            this.navi = navi;
        }

        public void run() {
            try {
                navi.stopRouteGuidance();
            } catch (Throwable ignored) {
                // Stock keeps working without the guard.
            }
        }
    }

    static void check(Runnable stop, boolean active, String why) {
        try {
            if (!active || stop == null || !enabled()) return;
            boolean owns = deviceOwnsNavi(handler);
            synchronized (Pcm4acNaviGuard.class) {
                if (checked < 20) {
                    checked++;
                    log("built-in route guidance active (" + why + "), CarPlay owns navigation: " + owns);
                }
                if (!owns || stops >= MAX_STOPS) return;
                stops++;
            }
            log("stopping the built-in route guidance, as stock does when CarPlay takes navigation");
            Thread t = new Thread(stop, "pcm4-navi-guard");
            t.setDaemon(true);
            t.start();
        } catch (Throwable ignored) {
            // Stock keeps working without the guard.
        }
    }

    private static synchronized void log(String text) {
        try {
            FileOutputStream out = new FileOutputStream(LOG, LOG.length() < LIMIT);
            try {
                out.write((System.currentTimeMillis() + " " + text + "\n").getBytes("US-ASCII"));
            } finally {
                out.close();
            }
        } catch (IOException ignored) {
            // Evidence is optional.
        }
    }
}
