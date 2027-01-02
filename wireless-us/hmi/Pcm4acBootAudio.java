package local.pcm4;

import de.audi.app.terminalmode.IContext;
import de.audi.app.terminalmode.audio.IAudioManager;
import de.audi.app.terminalmode.device.TMDeviceControl;
import de.audi.atip.base.FwServices;
import de.audi.atip.startup.LastmodeHandler;
import de.audi.atip.storage.IStorageAccess;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.util.Hashtable;

/**
 * 0.6.15 (MU0815), 0.7.5 (every profile; same start-up classes and entries): a boot whose
 * saved audio is CarPlay (48, or the CarPlay screen app 43) left by a wireless session.
 *
 * The black boots on MU0815 all start with lastmode audio 48 while no CarPlay
 * session exists (the wireless daemon dials after HMI startup, about 45 s).
 * Stock hands audio back to the car only when a session is torn down while the
 * HMI runs (PGen2DeviceVariantsHandler.cleanupAfterDeviceDisconnected); a power
 * off during a wireless session leaves 48 saved.
 *
 * Marker: namespace 20547 (our settings), key MARKER_KEY. Set (and flushed)
 * when CarPlay audio takes focus while a wireless CarPlay session is live;
 * cleared (flushed) when a wired session takes it; cleared without a flush when
 * audio focus moves away (a flushed clear could reach flash before the stock
 * lastmode write, which is not flushed).
 *
 * A (boot): LastmodeHandler.restoreLastmode passes the saved audio through
 * boot() before stock checkAndRepairLastMode. Saved 48/43 with the marker set
 * becomes AudioManager's lastAudioContext (namespace 1008 key 2) when that is a
 * valid audio app, else 1 (radio). An unreadable marker keeps stock.
 *
 * B (in app, by events): on the first CarPlay audio focus after boot, if no
 * CarPlay session has started yet and the marker is set, stock
 * AudioManager.releaseAudioFocus() hands audio to lastAudioContext. After that
 * first focus, or once any session starts, B is off until the next boot.
 *
 * S (0.7.11, boot screen): LastmodeHandler.restoreLastmode also passes the saved
 * screen app through screen(). A saved CarPlay screen (43) starts on Home (40):
 * wireless CarPlay cannot connect before HMI start-up finishes (~50 s), and stock
 * shows "loading Home" over the CarPlay screen until then. CarPlay takes the
 * screen again when the phone connects. Every boot with the switch file, whatever
 * the last session was (a wired phone then shows Home for a few seconds).
 *
 * E (0.8.5-rc4, rc5: session end during start-up): from 0.8.5 CarPlay (wired
 * or wireless) can start before the stock HMI start-up finishes. While start-up
 * runs, StartupManager's StartupFilter discards the state-machine event that
 * leaves the CarPlay screen when a session ends, so the screen stayed on an
 * empty CarPlay page (MU1101 0.8.5-rc3 boot 3: cable out at 38.6 s, Home only
 * at 59.0 s). rc4 queued Home at once; the filter also discarded the resulting
 * model update, so the record said Home while the screen stayed black (rc4
 * boot 1). The filter passes only key presses of apps with a start-up key code
 * (Navi, Map, Phone, Tuner, Media, Car, Tone); Home has none. rc5: when the last
 * live session ends before /tmp/startupFinishedFlag exists, E waits for the
 * flag and then, if no CarPlay session is live and the screen app is still
 * CarPlay (43), queues Home (40) through LastmodeHandler.enqueueLastmodeChange
 * (-1, 40), the call StartupManager.requestAppStart makes; stock picks Home
 * for a session end on every log.
 *
 * Everything is off unless the profile's runtime marker file exists. Every
 * entry point catches Throwable and leaves stock behaviour.
 */
public final class Pcm4acBootAudio {
    static final File ENABLED = new File("/mnt/app/root/pcm4-wireless/pcm4ac-boot-audio-handback");
    /* 0.7.0: the same switch under its pre-0.7.0 name, for an install whose wireless
     * build is still older (an upgrade that stopped after the wired step). */
    private static final File LEGACY = new File("/mnt/app/root/pcm4-wireless/cn-boot-audio-handback");

    private static boolean enabled() {
        return ENABLED.isFile() || LEGACY.isFile();
    }
    private static final File LOG = new File("/tmp/pcm4-boot-audio.log");
    private static final long LIMIT = 16384L;

    static final int NS = 20547;
    static final int MARKER_KEY = 1295253508;
    static final int MARKER_TAG = 0x57410000; // "WA"
    static final int MARKER_SET = MARKER_TAG | 1;
    static final int MARKER_CLEAR = MARKER_TAG;
    static final int MISSING = Integer.MIN_VALUE;
    static final int AUDIO_NS = 1008;
    static final int AUDIO_KEY = 2;
    static final int CARPLAY_SCREEN = 43;
    static final int CARPLAY_AUDIO = 48;
    static final int RADIO = 1;
    static final int HOME = 40;
    static final int DSI_CONNECTED = 1;
    static final int DSI_STARTED = 2;

    private static volatile FwServices fw;
    /** E: the stock handler restoreLastmode runs on (kept from boot()). */
    private static volatile LastmodeHandler lastmode;
    /** E: the stock start-up flag (the one the daemon and our threads wait for). */
    static File startupFlag = Pcm4acSmiProbe.STARTUP;
    private static final Hashtable liveWireless = new Hashtable();
    private static final Hashtable liveOther = new Hashtable();
    private static boolean sessionSeen;
    private static boolean firstFocusSeen;
    private static boolean focused;
    /** Last value this HMI run wrote or read; MISSING until known. */
    private static int known = MISSING;

    private Pcm4acBootAudio() {
    }

    // ---- decisions (host-tested) ----------------------------------------

    static boolean isCarPlay(int audio) {
        return audio == CARPLAY_AUDIO || audio == CARPLAY_SCREEN;
    }

    /** A: the audio restoreLastmode should use. marker is the raw stored value. */
    static int decide(int saved, int marker, int lastAudio, boolean lastValid) {
        if (!isCarPlay(saved) || marker != MARKER_SET) return saved;
        if (lastAudio > 0 && !isCarPlay(lastAudio) && lastValid) return lastAudio;
        return RADIO;
    }

    /** S: the screen app restoreLastmode should use. */
    static int decideScreen(int saved) {
        return saved == CARPLAY_SCREEN ? HOME : saved;
    }

    /** E: once start-up has finished after an early session end, queue Home? */
    static boolean homeOnEnd(boolean noneLive, boolean startupDone, int screen) {
        return noneLive && startupDone && screen == CARPLAY_SCREEN;
    }

    /** Marker after a CarPlay focus change; MISSING = leave it. */
    static int markerFor(boolean focus, boolean wirelessLive, boolean otherLive) {
        if (!focus) return MARKER_CLEAR;
        if (wirelessLive) return MARKER_SET;
        if (otherLive) return MARKER_CLEAR;
        return MISSING;
    }

    /** B: release on this focus event? */
    static boolean releaseNow(boolean focus, boolean firstFocus, boolean anySession, int marker) {
        return focus && firstFocus && !anySession && marker == MARKER_SET;
    }

    // ---- A: LastmodeHandler.restoreLastmode -----------------------------

    /** Called (via LastmodeHandler.pcm4BootAudio) with the saved audio, before stock repair. */
    public static int boot(int saved, FwServices services, LastmodeHandler handler) {
        try {
            if (!enabled()) {
                log("A: off (no profile marker) saved=" + saved);
                return saved;
            }
            fw = services;
            lastmode = handler;
            if (!isCarPlay(saved)) {
                log("A: saved=" + saved + " not CarPlay; stock");
                return saved;
            }
            long start = System.currentTimeMillis();
            IStorageAccess store = services.getStorageManager();
            int marker = store.getInt(NS, MARKER_KEY, MISSING);
            int last = store.getInt(AUDIO_NS, AUDIO_KEY, MISSING);
            boolean valid = last != MISSING && handler.isValidAudioLastmode(last);
            long took = System.currentTimeMillis() - start;
            synchronized (Pcm4acBootAudio.class) {
                if (marker == MARKER_SET || marker == MARKER_CLEAR) known = marker;
            }
            int target = decide(saved, marker, last, valid);
            log("A: saved=" + saved + " marker=" + markerName(marker) + " lastAudioContext=" + last
                + " valid=" + valid + " -> " + target + (target == saved ? " (stock)" : " (handed back)")
                + " read-ms=" + took);
            return target;
        } catch (Throwable error) {
            log("A: failed " + error.getClass().getName() + "; stock");
            return saved;
        }
    }

    // ---- S: LastmodeHandler.restoreLastmode (screen) --------------------

    /** Called (via LastmodeHandler.pcm4BootScreen) with the saved screen app, before stock repair. */
    public static int screen(int saved) {
        try {
            if (!enabled()) return saved;
            int target = decideScreen(saved);
            log("S: saved screen=" + saved + " -> " + target
                + (target == saved ? " (stock)" : " (Home; CarPlay returns when the phone connects)"));
            return target;
        } catch (Throwable error) {
            log("S: failed " + error.getClass().getName() + "; stock");
            return saved;
        }
    }

    // ---- sessions: TMDeviceControl.setConnectionStateByDSIState ---------

    public static void dsi(TMDeviceControl control, int state) {
        try {
            if (control == null || !enabled()) return;
            boolean wireless = Pcm4acWirelessFix.isWireless(control);
            boolean live = state == DSI_CONNECTED || state == DSI_STARTED;
            boolean held;
            boolean lastEnded = false;
            synchronized (Pcm4acBootAudio.class) {
                if (live) {
                    if (!sessionSeen) log("B: off, " + (wireless ? "wireless" : "wired") + " session dsi-state " + state);
                    sessionSeen = true;
                    (wireless ? liveWireless : liveOther).put(control, Boolean.TRUE);
                    (wireless ? liveOther : liveWireless).remove(control);
                } else {
                    boolean was = liveWireless.remove(control) != null;
                    was = liveOther.remove(control) != null || was;
                    lastEnded = was && liveWireless.isEmpty() && liveOther.isEmpty();
                }
                held = focused;
            }
            if (lastEnded) endedEarly(wireless, state);
            // CarPlay audio already held when the session goes live (resume).
            if (live && held) update(markerFor(true, wireless, !wireless), null, wireless ? "wireless session live" : "wired session live", true);
        } catch (Throwable ignored) {
            // Stock state handling runs regardless.
        }
    }

    /** E: waits for the start-up flag (at most E_WAIT_MS) off the stock call stack. */
    static final long E_WAIT_MS = 180000L;
    private static volatile boolean waiting;

    private static boolean anyLive() {
        synchronized (Pcm4acBootAudio.class) {
            return !liveWireless.isEmpty() || !liveOther.isEmpty();
        }
    }

    private static void endedEarly(final boolean wireless, final int state) {
        final LastmodeHandler handler = lastmode;
        if (handler == null || startupFlag.exists()) return;
        log("E: " + (wireless ? "wireless" : "wired") + " session ended (dsi-state " + state
            + ") before start-up finished; Home after start-up if still on CarPlay");
        synchronized (Pcm4acBootAudio.class) {
            if (waiting) return;
            waiting = true;
        }
        Thread worker = new Thread("PCM4-early-end") {
            public void run() {
                try {
                    long began = System.currentTimeMillis();
                    while (!startupFlag.exists() && System.currentTimeMillis() - began < E_WAIT_MS) Thread.sleep(250L);
                    boolean done = startupFlag.exists();
                    boolean live = anyLive();
                    int screen = handler.getLastmode(-1);
                    boolean home = homeOnEnd(!live, done, screen);
                    log("E: start-up finished=" + done + " after " + (System.currentTimeMillis() - began)
                        + " ms, session live=" + live + " screen=" + screen + (home ? " -> Home" : " -> stock"));
                    if (home) handler.enqueueLastmodeChange(-1, HOME);
                } catch (Throwable error) {
                    log("E: failed " + error.getClass().getName());
                } finally {
                    waiting = false;
                }
            }
        };
        worker.setDaemon(true);
        worker.start();
    }

    // ---- focus: TerminalModeBapCombi$AudioStateListener.audioFocusChanged

    public static void focus(boolean focus, IContext context) {
        try {
            if (!enabled()) return;
            boolean first;
            boolean anySession;
            boolean wirelessLive;
            boolean otherLive;
            synchronized (Pcm4acBootAudio.class) {
                focused = focus;
                first = focus && !firstFocusSeen;
                if (focus) firstFocusSeen = true;
                anySession = sessionSeen;
                wirelessLive = !liveWireless.isEmpty();
                otherLive = !liveOther.isEmpty();
            }
            IStorageAccess store = store(context);
            if (first) {
                int marker = store == null ? MISSING : store.getInt(NS, MARKER_KEY, MISSING);
                boolean release = releaseNow(focus, first, anySession, marker);
                log("B: first CarPlay audio focus session=" + anySession + " marker=" + markerName(marker)
                    + (release ? " -> releaseAudioFocus" : " -> stock"));
                if (release) {
                    release(context.getAudioManager());
                    return;
                }
            }
            // A clear on focus loss is not flushed: see the class comment.
            update(markerFor(focus, wirelessLive, otherLive), store,
                "focus=" + focus + " wireless=" + wirelessLive + " other=" + otherLive, focus);
        } catch (Throwable error) {
            log("focus failed " + error.getClass().getName());
        }
    }

    /** Stock hand-back, off the listener's call stack (it runs inside AudioManager's notification). */
    private static void release(final IAudioManager manager) {
        if (manager == null) {
            log("B: no AudioManager");
            return;
        }
        Thread worker = new Thread("PCM4-boot-audio") {
            public void run() {
                try {
                    synchronized (Pcm4acBootAudio.class) {
                        if (sessionSeen) {
                            log("B: session started first; not released");
                            return;
                        }
                    }
                    manager.releaseAudioFocus();
                    log("B: releaseAudioFocus done");
                } catch (Throwable error) {
                    log("B: release failed " + error.getClass().getName());
                }
            }
        };
        worker.setDaemon(true);
        worker.start();
    }

    // ---- marker storage --------------------------------------------------

    private static IStorageAccess store(IContext context) {
        FwServices services = fw;
        try {
            if (services != null) return services.getStorageManager();
        } catch (Throwable ignored) {
            // fall through to the app's framework access
        }
        try {
            return context == null ? null : context.getFramework().getStorageMgr();
        } catch (Throwable error) {
            return null;
        }
    }

    private static void update(int value, IStorageAccess given, String why, boolean flush) {
        if (value == MISSING) return;
        IStorageAccess store = given != null ? given : store(null);
        if (store == null) {
            log("marker " + markerName(value) + " not written (no storage) " + why);
            return;
        }
        synchronized (Pcm4acBootAudio.class) {
            if (known == MISSING) known = store.getInt(NS, MARKER_KEY, MISSING);
            if (known == value) return;
            known = value;
        }
        store.setInt(NS, MARKER_KEY, value);
        String flushed = "";
        if (flush) {
            FwServices services = fw;
            if (services != null) {
                services.flushStorage();
                flushed = " flushed";
            } else {
                flushed = " (no flush handle)";
            }
        }
        log("marker " + markerName(value) + flushed + " " + why);
    }

    static String markerName(int value) {
        if (value == MARKER_SET) return "set";
        if (value == MARKER_CLEAR) return "clear";
        if (value == MISSING) return "missing";
        return "unknown";
    }

    private static synchronized void log(String text) {
        try {
            FileOutputStream out = new FileOutputStream(LOG.getPath(), LOG.length() < LIMIT);
            try {
                out.write((System.currentTimeMillis() + " " + text + "\n").getBytes("US-ASCII"));
            } finally {
                out.close();
            }
        } catch (IOException ignored) {
            // Evidence is optional.
        } catch (Throwable ignored) {
            // Never disturb the caller.
        }
    }
}
