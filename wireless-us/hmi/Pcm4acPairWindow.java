package local.pcm4;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import org.dsi.ifc.base.DSIBase;
import org.dsi.ifc.bluetooth.DSIBluetooth;

/**
 * 0.6.16: the wireless CarPlay pairing window.
 *
 * Apple's wireless CarPlay setup (WWDC17 session 717): a long press of the
 * steering-wheel voice key, or a menu item in the car, starts pairing when no
 * phone is connected; only then does the head unit become discoverable. Known
 * phones reconnect on their own, dialled by the car.
 *
 * Two triggers open the window: a long press of the voice stalk while no
 * CarPlay device is active (stock SDSHMIListener.keyPressed, PTT_LONG), and
 * the "Connect Wireless CarPlay" row of the CarPlay settings page. While it is
 * open the PCM is Bluetooth discoverable (DSIBluetooth.setAccessibleMode 4,
 * the stock "visible" value); a phone that bonds during the window is probed
 * with the "pair" tag, which is what lets the wireless daemon dial a phone not
 * yet in its known list. The window ends at the first of: that bond, a
 * CarPlay session starting, WINDOW_MS, or the user stopping it; the stock
 * accessible mode is then put back (3, "not visible", unless it was visible
 * before or the user changed it meanwhile).
 *
 * Native voice control is never suppressed. Every entry point is called from
 * a stock method or our page and never throws.
 */
public final class Pcm4acPairWindow implements Runnable {
    static final File ENABLED = new File("/mnt/app/root/pcm4-wireless/pcm4ac-hmi-callback");
    /* 0.7.0: the same switch under its pre-0.7.0 name, for an install whose wireless
     * build is still older (an upgrade that stopped after the wired step). */
    private static final File LEGACY = new File("/mnt/app/root/pcm4-wireless/cn-hmi-callback");

    private static boolean enabled() {
        return ENABLED.isFile() || LEGACY.isFile();
    }
    static final File ACTIVE = new File("/ramdisk/var/run/pcm4-wireless/active");
    static final File RESETTING = new File("/mnt/persist/pcm4-wireless/resetting");
    /** Evidence and state for tools: present only while the window is open. */
    static final File WINDOW = new File("/tmp/carplay_pair_window");
    static final File LOG = new File("/tmp/pcm4-pair-window.log");

    static final long WINDOW_MS = 180000L;
    /** A finished window's result stays on the page this long. */
    static final long RESULT_MS = 8000L;
    /** A second trigger within this long of the first is the same press. */
    static final long DEBOUNCE_MS = 1500L;

    /** SDSHMIListener.keyPressed button codes (stock lookupswitch). */
    static final int PTT = 1400001, PTT_LONG = 1400002;
    /** DSIBluetooth accessible modes used by the stock Bluetooth settings. */
    static final int AM_CONNECTABLE_ONLY = 3, AM_GENERAL_ACCESSIBLE = 4, AM_AUTO_DISCOVERABLE_FULL = 5, AM_LIMITED = 6;
    /** DSIBluetooth.ATTR_ACCESSIBLEMODE. */
    static final int ATTR_ACCESSIBLEMODE = 1;
    /** SmartphoneIntegration connection states with a running session. */
    static final int SI_CONNECTED = 1, SI_STARTED = 2;

    /** View phases for the settings page. */
    static final int IDLE = 0, OPEN = 1, PAIRED = 2, CARPLAY = 3, TIMEOUT = 4, STOPPED = 5, FAILED = 6,
        BUSY = 7, UNAVAILABLE = 8;

    /** Mode to put back after an HMI restart during a window; -1 none. */
    static int staleRestore = -1;
    static final Pcm4acPairWindow INSTANCE = new Pcm4acPairWindow();

    private DSIBluetooth bluetooth;
    /** Last ATTR_ACCESSIBLEMODE value, -1 unknown. */
    private int mode = -1;
    /** Mode to put back when the window ends; -1: leave it. */
    private int restore = -1;
    private boolean open;
    private long openedAt, until, lastTrigger = -DEBOUNCE_MS - 1;
    private String reason = "";
    private int result = IDLE;
    private long resultAt;
    /** SI devices with a running session (bit per device id 0..31) and any above. */
    private int sessions;
    private boolean sessionHigh;
    private boolean timer;
    private Runnable listener;
    private int sequence;

    static {
        try {
            if (enabled()) {
                // An HMI restart while a window was open: the file is stale.
                staleRestore = readRestore();
                boolean stale = WINDOW.exists() && WINDOW.delete();
                log(System.currentTimeMillis(), "pair window class loaded" + (stale ? "; stale window file removed, restore "
                    + staleRestore + " once Bluetooth is known" : ""));
            }
        } catch (Throwable ignored) {
            // Evidence is optional.
        }
    }

    Pcm4acPairWindow() {
    }

    // ---- hooks -------------------------------------------------------------

    /** Entry of stock SDSHMIListener.keyPressed(button, ...); handler is its terminalModeSDSHandler. */
    public static void sdsKey(Object handler, int button) {
        if (button != PTT_LONG) return;
        try {
            boolean device = false;
            try {
                device = handler != null
                    && ((de.audi.app.sdsmanager.apps.terminalmode.ITerminalModeSDSHandler) handler).isTerminalModeDeviceActive();
            } catch (Throwable unknown) {
                device = false;
            }
            if (device) {
                if (enabled()) log(System.currentTimeMillis(), "voice key long press: CarPlay device active, Siri gets it");
                return;
            }
            INSTANCE.open("stalk", System.currentTimeMillis());
        } catch (Throwable ignored) {
            // Native voice control runs whatever happens here.
        }
    }

    /** Pcm4acBluetoothProbe, once the DSIBluetooth service is known (after HMI startup). */
    public static void bluetooth(DSIBase base) {
        try {
            if (!(base instanceof DSIBluetooth)) return;
            int back;
            synchronized (INSTANCE) {
                INSTANCE.bluetooth = (DSIBluetooth) base;
                back = INSTANCE.open ? -1 : staleRestore;
                staleRestore = -1;
            }
            if (back >= 0) {
                ((DSIBluetooth) base).setAccessibleMode(back);
                log(System.currentTimeMillis(), "accessible mode -> " + back + " (window left open by an HMI restart)");
            }
        } catch (Throwable ignored) {
            // Without it the window cannot open (FAILED).
        }
    }

    /** Entry of terminalmode BTDSIController.updateAccessibleMode (stock body is empty). */
    public static void accessibleMode(int value, boolean flag, int valid) {
        try {
            if (valid != 1) return;
            int before;
            synchronized (INSTANCE) { before = INSTANCE.mode; INSTANCE.mode = value; }
            if (before != value && enabled()) {
                log(System.currentTimeMillis(), "accessible mode " + before + " -> " + value + (flag ? " (flag)" : ""));
            }
        } catch (Throwable ignored) {
            // Evidence is optional.
        }
    }

    /** Entry of terminalmode BTDSIController.responseSetAccessibleMode. */
    public static void accessibleResponse(int value) {
        try {
            if (enabled()) log(System.currentTimeMillis(), "set accessible mode response " + value);
        } catch (Throwable ignored) {
            // Evidence is optional.
        }
    }

    /** Pcm4acSmiProbe.connection: SI device connection state (wired and wireless). */
    public static void connection(int device, int state, int valid) {
        try {
            if (valid != 1) return;
            INSTANCE.session(device, state == SI_CONNECTED || state == SI_STARTED, System.currentTimeMillis());
        } catch (Throwable ignored) {
            // Evidence is optional.
        }
    }

    /**
     * Pcm4acBluetoothProbe: a phone newly bonded. True while the window is open,
     * which tags its probe "pair"; the window then ends (PAIRED). Also true,
     * with no window, while the PCM itself is visible (modes 4-6: the stock
     * Bluetooth "connect new device" or visible setting), so pairing from the
     * PCM Bluetooth menu still gets the CarPlay prompt.
     */
    public static boolean bonded(long now) {
        try {
            return INSTANCE.bond(now);
        } catch (Throwable ignored) {
            return false;
        }
    }

    // ---- settings page -----------------------------------------------------

    /** Pcm4acBluetoothProbe: is the window open (a reconnecting bonded phone is tagged "pair"). */
    public static boolean windowOpen() {
        synchronized (INSTANCE) { return INSTANCE.open; }
    }

    /** The page row: open the window, or stop it when open. */
    public static void toggle() {
        try {
            long now = System.currentTimeMillis();
            boolean stop;
            synchronized (INSTANCE) { stop = INSTANCE.open; }
            if (stop) INSTANCE.close(STOPPED, "stopped from the settings page", now);
            else INSTANCE.open("menu", now);
        } catch (Throwable ignored) {
            // The page shows the state it reads next.
        }
    }

    /** The page's refresh hook (posted through the HMI dispatcher by the page); null to stop. */
    public static void listen(Runnable page) {
        synchronized (INSTANCE) { INSTANCE.listener = page; }
    }

    /** {phase, seconds left (OPEN only)}. */
    public static int[] view() {
        return INSTANCE.view(System.currentTimeMillis());
    }

    // ---- state -------------------------------------------------------------

    synchronized int[] view(long now) {
        if (open) return new int[] { OPEN, (int) Math.max(0L, (until - now + 999L) / 1000L) };
        if (!enabled() || !ACTIVE.isFile()) return new int[] { UNAVAILABLE, 0 };
        if (inSession()) return new int[] { BUSY, 0 };
        if (result != IDLE && now >= resultAt && now - resultAt < RESULT_MS) return new int[] { result, 0 };
        return new int[] { IDLE, 0 };
    }

    private boolean inSession() {
        return sessions != 0 || sessionHigh;
    }

    /** Why the window cannot open now, or null. */
    synchronized String blocked() {
        if (!enabled() || !ACTIVE.isFile()) return "wireless CarPlay not active";
        if (RESETTING.exists()) return "wireless reset in progress";
        if (inSession()) return "CarPlay session running";
        if (bluetooth == null) return "Bluetooth service not known yet";
        return null;
    }

    boolean open(String why, long now) {
        int previous;
        boolean extended = false;
        synchronized (this) {
            if (now >= lastTrigger && now - lastTrigger < DEBOUNCE_MS) return open;
            lastTrigger = now;
            if (open) {
                until = now + WINDOW_MS; // a second press restarts the countdown
                log(now, "pair window extended (" + why + ")");
                notifyPage();
                extended = true;
            }
        }
        if (extended) {
            Pcm4acBluetoothProbe.pairConnected(now);
            return true;
        }
        String no = blocked();
        if (no != null) {
            synchronized (this) {
                result = no.startsWith("CarPlay") ? BUSY : no.startsWith("Bluetooth") ? FAILED : UNAVAILABLE;
                resultAt = now;
            }
            if (enabled()) log(now, "pair window not opened (" + why + "): " + no);
            notifyPage();
            return false;
        }
        DSIBluetooth bt;
        int target;
        synchronized (this) {
            bt = bluetooth;
            previous = mode;
            // Already visible (the stock "visible" setting): leave it as it is afterwards.
            restore = previous == AM_GENERAL_ACCESSIBLE || previous == AM_AUTO_DISCOVERABLE_FULL ? -1
                : previous > 0 ? previous : AM_CONNECTABLE_ONLY;
            open = true;
            openedAt = now;
            until = now + WINDOW_MS;
            reason = why;
            result = IDLE;
            sequence++;
            target = restore;
        }
        try {
            if (target >= 0) bt.setAccessibleMode(AM_GENERAL_ACCESSIBLE);
        } catch (Throwable failure) {
            synchronized (this) { open = false; restore = -1; result = FAILED; resultAt = now; }
            log(now, "pair window not opened (" + why + "): setAccessibleMode failed " + failure.getClass().getName());
            notifyPage();
            return false;
        }
        writeWindow(now);
        log(now, "pair window open reason=" + why + " for " + (WINDOW_MS / 1000L) + " s; accessible mode "
            + previous + (target >= 0 ? " -> 4, restore " + target : " already visible"));
        startTimer();
        notifyPage();
        Pcm4acBluetoothProbe.pairConnected(now);
        return true;
    }

    void close(int how, String why, long now) {
        DSIBluetooth bt;
        int back, current;
        synchronized (this) {
            if (!open) return;
            open = false;
            result = how;
            resultAt = now;
            bt = bluetooth;
            back = restore;
            current = mode;
            restore = -1;
        }
        String restored = "";
        // Put the stock mode back unless the user changed visibility meanwhile.
        if (back >= 0 && (current == AM_GENERAL_ACCESSIBLE || current < 0)) {
            try {
                bt.setAccessibleMode(back);
                restored = "; accessible mode -> " + back;
            } catch (Throwable failure) {
                restored = "; restoring accessible mode failed " + failure.getClass().getName();
            }
        } else if (back >= 0) {
            restored = "; accessible mode " + current + " kept (changed in the PCM)";
        }
        try {
            WINDOW.delete();
        } catch (Throwable ignored) {
            // Only evidence.
        }
        log(now, "pair window closed: " + why + " after " + Math.max(0L, now - openedAt) / 1000L + " s" + restored);
        notifyPage();
    }

    boolean bond(long now) {
        int visible;
        synchronized (this) {
            visible = open ? -1 : mode;
        }
        // 0.6.17: a first pairing by any route (window, the PCM's own Bluetooth
        // menu, or started from the iPhone) is always tagged "pair": the car makes
        // one CarPlay call so iOS can ask "Use CarPlay?". It happens only at the
        // bond; a phone that declines is not called again (iOS remembers, and the
        // daemon keeps it out for the drive). Phones bonded earlier still need the
        // menu action or the window.
        if (visible >= 0) {
            boolean pcm = visible >= AM_GENERAL_ACCESSIBLE && visible <= AM_LIMITED;
            if (enabled()) log(now, "new bond " + (pcm ? "while the PCM is visible (mode " + visible + ")"
                : "outside the pairing window (mode " + visible + ")") + ": first pairing, one CarPlay call");
            return true;
        }
        close(PAIRED, "phone paired", now);
        return true;
    }

    void session(int device, boolean live, long now) {
        boolean starts;
        synchronized (this) {
            boolean before = inSession();
            if (device >= 0 && device < 32) {
                if (live) sessions |= 1 << device; else sessions &= ~(1 << device);
            } else {
                sessionHigh = live;
            }
            starts = !before && inSession();
        }
        if (starts) close(CARPLAY, "CarPlay session started", now);
        if (starts || !live) notifyPage();
    }

    /** One daemon thread per window: countdown refreshes and the timeout. */
    private void startTimer() {
        synchronized (this) {
            if (timer) return;
            timer = true;
        }
        try {
            Thread thread = new Thread(this, "pcm4-pair-window");
            thread.setDaemon(true);
            thread.start();
        } catch (Throwable failure) {
            synchronized (this) { timer = false; }
            log(System.currentTimeMillis(), "pair window timer failed " + failure.getClass().getName());
            // Without a timer the window would never time out.
            close(FAILED, "no timer", System.currentTimeMillis());
        }
    }

    public void run() {
        while (true) {
            try {
                Thread.sleep(1000L);
            } catch (InterruptedException stop) {
                synchronized (this) { timer = false; }
                return;
            }
            long now = System.currentTimeMillis();
            boolean expired;
            synchronized (this) {
                expired = open && now >= until;
            }
            if (expired) close(TIMEOUT, "timed out", now);
            boolean ended;
            synchronized (this) { ended = !open; }
            if (!ended) {
                notifyPage();
                continue;
            }
            // One more refresh once the result has been shown, then stop
            // (unless a new window opened meanwhile).
            try {
                Thread.sleep(RESULT_MS);
            } catch (InterruptedException stop) {
                synchronized (this) { timer = false; }
                return;
            }
            notifyPage();
            synchronized (this) {
                if (!open) {
                    timer = false;
                    return;
                }
            }
        }
    }

    private void notifyPage() {
        Runnable page;
        synchronized (this) { page = listener; }
        if (page == null) return;
        try {
            page.run();
        } catch (Throwable ignored) {
            // The page reads the state on its next refresh.
        }
    }

    private void writeWindow(long now) {
        try {
            String text;
            synchronized (this) {
                text = "reason=" + reason + " opened=" + openedAt + " until=" + until + " seq=" + sequence
                    + " restore=" + restore + "\n";
            }
            write(WINDOW, text);
        } catch (Throwable ignored) {
            // Only evidence.
        }
    }

    /** restore=N from a window file left by an earlier HMI run; -1 when absent or unreadable. */
    static int readRestore() {
        try {
            if (!WINDOW.isFile() || WINDOW.length() > 256L) return -1;
            java.io.FileInputStream in = new java.io.FileInputStream(WINDOW);
            byte[] data = new byte[(int) WINDOW.length()];
            int n = 0;
            try {
                while (n < data.length) {
                    int r = in.read(data, n, data.length - n);
                    if (r < 0) break;
                    n += r;
                }
            } finally {
                in.close();
            }
            String text = new String(data, 0, n, "US-ASCII");
            int at = text.indexOf("restore=");
            if (at < 0) return -1;
            int end = at + 8;
            while (end < text.length() && (Character.isDigit(text.charAt(end)) || text.charAt(end) == '-')) end++;
            int value = Integer.parseInt(text.substring(at + 8, end));
            return value >= 1 && value <= 6 ? value : -1;
        } catch (Throwable unreadable) {
            return -1;
        }
    }

    private static void write(File file, String text) throws IOException {
        FileOutputStream out = new FileOutputStream(file, false);
        try {
            out.write(text.getBytes("US-ASCII"));
        } finally {
            out.close();
        }
    }

    static void log(long time, String text) {
        try {
            if (!enabled()) return;
            FileOutputStream out = new FileOutputStream(LOG, LOG.length() < 32768L);
            try {
                out.write((time + " " + text + "\n").getBytes("US-ASCII"));
            } finally {
                out.close();
            }
        } catch (Throwable ignored) {
            // Evidence is optional.
        }
    }
}
