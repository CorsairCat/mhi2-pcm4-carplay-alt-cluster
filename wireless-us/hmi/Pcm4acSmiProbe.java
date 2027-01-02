package local.pcm4;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import org.dsi.ifc.smartphoneintegration.Device;

/**
 * Records how the CN MU0815 HMI handles a wireless CarPlay phone published by
 * SI: DSI discovery and connection-state input, the TMDeviceControl states it
 * passes through, and whether CarPlayDSIManager.activate (startService) runs.
 * Every entry point is called first thing in a stock method and never throws.
 */
public final class Pcm4acSmiProbe {
    private static final File ENABLED = new File("/mnt/app/root/pcm4-wireless/pcm4ac-hmi-callback");
    /* 0.7.0: the same switch under its pre-0.7.0 name, for an install whose wireless
     * build is still older (an upgrade that stopped after the wired step). */
    private static final File LEGACY = new File("/mnt/app/root/pcm4-wireless/cn-hmi-callback");

    private static boolean enabled() {
        return ENABLED.isFile() || LEGACY.isFile();
    }
    private static final File LOG = new File("/tmp/pcm4-smi-callback.log");
    private static final long LIMIT = 32768L;
    /** 0.6.13: HMI startup finished (the same flag the wireless daemon waits for). */
    static final File STARTUP = new File("/tmp/startupFinishedFlag");
    /** After this long without the flag, one "still waiting" note (no start). */
    static final long STARTUP_FALLBACK_MS = 120000L;
    private static boolean timingLogged;

    static {
        // Unconditional, once per HMI start: tells "hooked classes never ran"
        // apart from "trial flag not visible to the HMI user" (A11 had no lines).
        try {
            boolean enabled = false;
            String detail = "";
            try {
                enabled = enabled();
                if (!enabled) detail = " parent-dir=" + ENABLED.getParentFile().isDirectory();
            } catch (Throwable error) {
                detail = " check-error=" + error.getClass().getName();
            }
            // 0.7.18: the navigation start wait the HMI got from lsd.sh (ms; "stock" = 20 s).
            log("smi probe class loaded enabled=" + enabled + detail
                    + " vm=" + System.getProperty("java.vm.version")
                    + " nav-wait=" + System.getProperty("WAIT_FOR_MAP_AVAILABLE", "stock"));
        } catch (Throwable ignored) {
            // Evidence is optional.
        }
    }

    private Pcm4acSmiProbe() {
    }

    /** SmartphoneIntegrationDSIListener.updateDiscoveredDevices. */
    public static void devices(Device[] devices, int valid) {
        try {
            wlanDevices(devices);
        } catch (Throwable ignored) {
            // The iPod hold is optional.
        }
        try {
            if (enabled()) log(describe(devices, valid));
        } catch (Throwable ignored) {
            // Keep the stock DSI notification independent of the optional trial.
        }
    }

    /* 0.7.14: wireless CarPlay session state for the iPod hold. Stock DSI
     * values (org.dsi.ifc.smartphoneintegration.Constants): connection type
     * WLAN = 2, connection state STARTED = 2. */
    static final int CONNECTIONTYPE_WLAN = 2;
    static final int CONNECTIONSTATE_STARTED = 2;
    static final int MEDIATYPE_IPOD = 24;
    private static int[] wlanIds = new int[0];
    private static int wirelessDevice = -1;
    private static int holds;

    static synchronized void wlanDevices(Device[] devices) {
        if (devices == null) return;
        int[] ids = new int[devices.length];
        int n = 0;
        for (int i = 0; i < devices.length; i++) {
            if (devices[i] != null && devices[i].connectionType == CONNECTIONTYPE_WLAN) ids[n++] = devices[i].deviceID;
        }
        int[] kept = new int[n];
        System.arraycopy(ids, 0, kept, 0, n);
        wlanIds = kept;
    }

    static synchronized void wirelessState(int device, int state) {
        if (state == CONNECTIONSTATE_STARTED) {
            for (int i = 0; i < wlanIds.length; i++) {
                if (wlanIds[i] == device) {
                    wirelessDevice = device;
                    return;
                }
            }
        }
        if (device == wirelessDevice) wirelessDevice = -1;
    }

    static synchronized boolean wirelessActive() {
        return wirelessDevice != -1;
    }

    /** 0.7.14: SourceController.checkAutomaticSourceChange entry. True (skip the
     *  stock automatic switch) only while wireless CarPlay runs and every newly
     *  inserted slot is an iPod: Apple's rule is that a running CarPlay session
     *  is not interrupted by a USB connection, so plugging the iPhone in to
     *  charge must not move the sound to the iPod source. Any other inserted
     *  media (USB stick, SD card) switches as stock. Never throws. */
    public static boolean holdIpodSwitch(de.audi.app.media.source.ISource[] sources) {
        try {
            if (sources == null || !wirelessActive()) return false;
            boolean ipod = false;
            for (int i = 0; i < sources.length; i++) {
                if (sources[i] == null) continue;
                java.util.List slots = sources[i].getSlots();
                if (slots == null) continue;
                for (java.util.Iterator it = slots.iterator(); it.hasNext();) {
                    de.audi.app.media.source.ISourceSlot slot = (de.audi.app.media.source.ISourceSlot) it.next();
                    if (slot == null || !slot.isLoading()) continue;
                    if (slot.getMediaType() != MEDIATYPE_IPOD) return false;
                    ipod = true;
                }
            }
            if (ipod) held("automatic");
            return ipod;
        } catch (Throwable ignored) {
            return false;
        }
    }

    /** 0.7.14: SourceController.ipodAMIandA2DPSwitch entry (Bluetooth audio to
     *  iPod move). Skipped while wireless CarPlay runs. Never throws. */
    public static boolean holdIpodBtSwitch(de.audi.app.media.source.ISource[] sources) {
        try {
            if (sources == null || !wirelessActive()) return false;
            for (int i = 0; i < sources.length; i++) {
                // Stock acts only when the USB (10) or Bluetooth (11) source changed.
                if (sources[i] != null && (sources[i].getType() == 10 || sources[i].getType() == 11)) {
                    held("bluetooth-to-ipod");
                    return true;
                }
            }
            return false;
        } catch (Throwable ignored) {
            return false;
        }
    }

    /** 0.7.15: SourceController.slotsChanged ("active media available again")
     *  and reactivateSelectedSource call triggerSourceActivation only when this
     *  is false. True only while wireless CarPlay runs and the source to
     *  activate is an iPod: that activation pauses the CarPlay phone and takes
     *  the car's media audio. The user choosing the iPod is not affected
     *  (activateSource). Never throws. */
    public static boolean holdIpodActivation(de.audi.app.media.source.ActivationContext context) {
        try {
            if (context == null || !wirelessActive()) return false;
            de.audi.app.media.source.ISourceSlot slot = context.getSlot();
            if (slot == null || slot.getMediaType() != MEDIATYPE_IPOD) return false;
            held("reactivation");
            return true;
        } catch (Throwable ignored) {
            return false;
        }
    }

    private static void held(String which) {
        int n;
        synchronized (Pcm4acSmiProbe.class) {
            n = ++holds;
        }
        if (n <= 20 && enabled()) log("held " + which + " iPod source switch during wireless CarPlay n=" + n);
    }

    /** SmartphoneIntegrationDSIListener.updateDeviceConnectionState. */
    public static void connection(int device, int state, int method, int valid) {
        // 0.6.16: a CarPlay session (wired or wireless) ends the pairing window.
        Pcm4acPairWindow.connection(device, state, valid);
        try {
            wirelessState(device, state);
        } catch (Throwable ignored) {
            // The iPod hold is optional.
        }
        try {
            if (enabled()) {
                log("dsi connection device=" + device + " state=" + state + " method=0x"
                        + Integer.toHexString(method) + " valid=" + valid);
            }
        } catch (Throwable ignored) {
            // Evidence is optional.
        }
    }

    /** TMDeviceControl.setConnectionStateByDSIState, after the device lookup. */
    public static void dsiState(int state) {
        try {
            if (enabled()) log("tm device dsi-state=" + state);
        } catch (Throwable ignored) {
            // Evidence is optional.
        }
    }

    /**
     * 0.8.5: the HMI's CarPlay app has started (its first device-control state,
     * NotDiscovered.enter). The wireless daemon starts a session from this point
     * on, as stock does for a USB iPhone; before 0.8.5 it waited for
     * /tmp/startupFinishedFlag. Written once per boot, only with the wireless install.
     */
    static File appStarted = new File("/tmp/pcm4-carplay-app-started");
    private static boolean appStartedWritten;

    static void appStarted(String tag) {
        if (appStartedWritten || !"NotDiscovered.enter".equals(tag)) return;
        appStartedWritten = true;
        try {
            new FileOutputStream(appStarted).close();
            log("CarPlay app started: " + appStarted.getPath() + " written");
        } catch (Throwable t) {
            log("CarPlay app started: flag not written (" + t.getClass().getName() + ")");
        }
    }

    /** Entry of a TMDeviceControl state method or CarPlayDSIManager.activate. */
    public static void mark(String tag) {
        try {
            if (enabled()) {
                appStarted(tag);
                log("tm " + tag);
            }
        } catch (Throwable ignored) {
            // Evidence is optional.
        }
    }

    /** A Pcm4acWirelessFix decision. */
    public static void fix(String text) {
        try {
            if (enabled()) log("fix " + text);
        } catch (Throwable ignored) {
            // Evidence is optional.
        }
    }

    private static int npTracks, npPositions;

    /** 0.6.12: CurrentPlayingTrackHandler.updateNowPlayingData (CarPlay page
     *  track labels). Field lengths only, never the text. 0.7.14: the first 10,
     *  then every 30th (0.6.12-0.7.13: first and every 30th). */
    public static void npTrack(de.audi.app.terminalmode.events.TrackDataChangedEvent event) {
        try {
            int n = ++npTracks;
            if ((n <= 10 || n % 30 == 0) && enabled()) {
                if (event == null) {
                    log("np page track n=" + n + " event=null");
                } else {
                    log("np page track n=" + n + " title=" + length(event.getTitle())
                            + " artist=" + length(event.getArtist()) + " album=" + length(event.getAlbum())
                            + " duration=" + (event.getDuration() > 0));
                }
            }
        } catch (Throwable ignored) {
            // Evidence is optional.
        }
    }

    /** CurrentPlayingTrackHandler.updatePlayPosition. First and every 60th. */
    public static void npPosition() {
        try {
            int n = ++npPositions;
            if ((n == 1 || n % 60 == 0) && enabled()) log("np page position n=" + n);
        } catch (Throwable ignored) {
            // Evidence is optional.
        }
    }

    /** TerminalModeBapCombi$AudioStateListener.audioFocusChanged: the cluster
     *  takes CarPlay track data only while this is true. */
    public static void npFocus(boolean focus) {
        try {
            if (enabled()) log("np cluster audio-focus=" + focus);
        } catch (Throwable ignored) {
            // Evidence is optional.
        }
    }

    /* 0.7.16: what the cluster audio module (BAP) does with CarPlay track data.
     * Lengths, ids and flags only, never the text. App 3 = TerminalMode. */
    private static int clStations, clSends;
    private static boolean clReducedLogged;

    private static boolean sample(int n) {
        return n <= 20 || n % 30 == 0;
    }

    /** AbstractAppConnectorAudio.updateCurrentStation entry (all audio apps; only
     *  TerminalMode is logged). focus false = stock does not send it. */
    public static void clusterStation(int app, boolean focus,
            de.audi.atip.interapp.combi.bap.audio.data.CombiBAPCurrentStationInfo info) {
        try {
            if (app != 3 || !enabled()) return;
            int n = ++clStations;
            if (!clReducedLogged) {
                clReducedLogged = true;
                log("np bap coding reduced-audio-info=" + de.audi.app.combi.bap.fw.CombiCodingAccess.isReducedAudioInformation());
            }
            if (!sample(n)) return;
            if (info == null) {
                log("np bap station n=" + n + " focus=" + focus + " info=null");
            } else {
                log("np bap station n=" + n + " focus=" + focus + " primary=" + length(info.getPrimaryInformation())
                        + " secondary=" + length(info.getSecondaryInformation())
                        + " tertiary=" + length(info.getTertiaryInformation()));
            }
        } catch (Throwable ignored) {
            // Evidence is optional.
        }
    }

    /** AbstractAppConnectorAudio.sendCurrentStationProperties entry: functions 21,
     *  22 and 51 go out now, or are queued while a function sync runs. */
    public static void clusterSend(int app, de.audi.app.bap.fw.functionsync.IFunctionSynchronizationHandler sync) {
        try {
            if (app != 3 || !enabled()) return;
            int n = ++clSends;
            if (!sample(n)) return;
            if (sync == null) {
                log("np bap send n=" + n + " sync=null");
            } else {
                log("np bap send n=" + n + " sync-type=" + sync.getCurrentSyncType() + " state=" + sync.getSyncState()
                        + " active=" + sync.isSyncActive() + " pending=" + sync.isSyncPending()
                        + " cancelled=" + sync.isSyncCancelled() + " disabled=" + sync.isFunctionSyncDisabled()
                        + " queued-sent=" + sync.isQueuedPropertiesSent());
            }
        } catch (Throwable ignored) {
            // Evidence is optional.
        }
    }

    /** AbstractAppConnectorAudio.updateActiveSource entry: the source type
     *  (37 = CarPlay) and whether stock sends it (focus). */
    public static void clusterSource(int app, boolean focus,
            de.audi.atip.interapp.combi.bap.audio.data.CombiBAPAudioSource source) {
        try {
            if (app != 3 || !enabled()) return;
            log("np bap source type=" + (source == null ? -1 : source.getSourceType()) + " focus=" + focus);
        } catch (Throwable ignored) {
            // Evidence is optional.
        }
    }

    private static int clInfoStates;

    /** AbstractAppConnectorAudio.updateActiveInfoState entry: the cluster's
     *  info state (0 = no error, 9 = being loaded: no text shown). */
    public static void clusterInfoState(int app, boolean focus, int state) {
        try {
            if (app != 3 || !enabled()) return;
            int n = ++clInfoStates;
            if (sample(n)) log("np bap info-state n=" + n + " state=" + state + " focus=" + focus);
        } catch (Throwable ignored) {
            // Evidence is optional.
        }
    }

    /** AudioApplicationInFocusHandler.updateAudioFocus entry: the audio context
     *  (48 = CarPlay) and the cluster audio app before it (3 = TerminalMode). */
    public static void clusterFocus(int scope, int context, int before) {
        try {
            if (enabled()) log("np bap focus scope=" + scope + " context=" + context + " app-before=" + before);
        } catch (Throwable ignored) {
            // Evidence is optional.
        }
    }

    /** 0.7.14: Bluetooth hands-free call flag for the wireless hook ("1" while a
     *  call on the paired phone is not idle, else "0"). The hook keeps the phone's
     *  Bluetooth link (no disableBluetooth) while it reads "1". */
    static final File CALL = new File("/tmp/pcm4-bt-call");
    private static int callState = -1;
    private static int callChanges;

    /** TelTerminalModeHandler.updateGlobalTelephoneStateProperty: every global
     *  telephone state update. Written only on a change; never throws. */
    public static void telState(de.audi.app.phone.core.state.IGlobalTelephoneStateStruct state) {
        try {
            if (state == null) return;
            int active = (callActive(state.getPrimaryDeviceState())
                    || callActive(state.getAssociatedDeviceState())) ? 1 : 0;
            if (active == callState) return;
            callState = active;
            FileOutputStream out = new FileOutputStream(CALL, false);
            try {
                out.write(active == 1 ? '1' : '0');
                out.write('\n');
            } finally {
                out.close();
            }
            int n = ++callChanges;
            if (n <= 20 && enabled()) log("phone call active=" + (active == 1) + " n=" + n);
        } catch (Throwable ignored) {
            // The flag is optional: without it the hook behaves as in 0.7.13.
        }
    }

    private static boolean callActive(de.audi.app.phone.core.dsi.ITelDSIMobileEquipmentDeviceState device) {
        if (device == null) return false;
        de.audi.app.phone.core.state.CallStateStruct calls = device.getCallState();
        return calls != null && !calls.isIdle();
    }

    /**
     * 0.6.13: our own threads (vehicle data, Bluetooth subscription) call the HMI's
     * service registry and DSI only after HMI startup, never next to the stock
     * startup thread. Blocks the calling thread (never a stock one) until the
     * startup flag exists. There is no fallback start: if the flag never appears
     * (an HMI that never finished starting), our threads never touch the
     * registry; one note is logged after STARTUP_FALLBACK_MS. Never throws.
     */
    public static boolean awaitStartup(String who) {
        return awaitStartup(who, STARTUP, STARTUP_FALLBACK_MS, Long.MAX_VALUE);
    }

    /** Waits for flag; notes once after noteMs; gives up (false) only after giveUpMs (tests). */
    static boolean awaitStartup(String who, File flag, long noteMs, long giveUpMs) {
        long started = System.currentTimeMillis();
        boolean seen = false;
        try {
            // Counted in steps, not by the wall clock: the unit's clock can be set while we wait.
            for (long waited = 0; ; waited += 500) {
                if (flag.exists()) {
                    seen = true;
                    break;
                }
                if (waited == noteMs) {
                    try {
                        if (enabled()) {
                            log("boot " + who + " still waiting for the HMI startup flag after "
                                    + (noteMs / 1000) + " s");
                            bootTiming();
                        }
                    } catch (Throwable ignored) {
                        // Evidence is optional.
                    }
                }
                if (waited >= giveUpMs) break;
                Thread.sleep(500);
            }
        } catch (Throwable stop) {
            // Interrupted: never go on into a still-starting HMI.
            return false;
        }
        try {
            if (seen && enabled()) {
                log("boot " + who + " starts after the HMI startup flag (waited "
                        + (System.currentTimeMillis() - started) + " ms)");
                bootTiming();
            }
        } catch (Throwable ignored) {
            // Evidence is optional.
        }
        return seen;
    }

    /** Once per HMI start: when the stock services and the startup flags appeared (file times, ms). */
    static void bootTiming() {
        synchronized (Pcm4acSmiProbe.class) {
            if (timingLogged) return;
            timingLogged = true;
        }
        String ram = "/ramdisk/var/run/pcm4-wireless/";
        log("boot timing now=" + System.currentTimeMillis()
                + " btstack=" + new File(ram + "started.btstack").lastModified()
                + " si=" + new File(ram + "started.smartphone_integrator").lastModified()
                + " si-startup-done=" + new File("/tmp/smFlagStartupDone").lastModified()
                + " hmi-startup-finished=" + STARTUP.lastModified()
                + " mmx-startup-finished=" + new File("/tmp/MMX-startup-finished").lastModified()
                + " (0 = absent)");
    }

    static String length(String value) {
        return value == null ? "null" : String.valueOf(value.length());
    }

    static String describe(Device[] devices, int valid) {
        StringBuffer text = new StringBuffer("dsi discovered valid=").append(valid);
        if (devices == null) return text.append(" devices=null").toString();
        text.append(" devices=").append(devices.length);
        for (int i = 0; i < devices.length && i < 8; i++) {
            Device device = devices[i];
            if (device == null) {
                text.append(" [null]");
                continue;
            }
            text.append(" [id=").append(device.deviceID)
                .append(" type=").append(device.connectionType)
                .append(" method=0x").append(Integer.toHexString(device.connectionMethod))
                .append(" addr=").append(address(device.deviceAddress))
                .append(" named=").append(device.deviceName != null && device.deviceName.length() > 0)
                .append(']');
        }
        return text.toString();
    }

    /** Shape and a stable digest of the address, never the address itself. */
    static String address(String value) {
        if (value == null) return "null";
        if (value.length() == 0) return "empty";
        return "len" + value.length() + ":" + Integer.toHexString(value.toUpperCase().hashCode());
    }

    /** 0.7.17: cluster skip into CarPlay (Pcm4acCarplaySkip, CN-family HMI). Counts only. */
    static void carplaySkip(String detail) {
        try {
            if (enabled()) log("np skip " + detail);
        } catch (Throwable ignored) {
            // Evidence is optional.
        }
    }

    /** 0.7.19: the cluster's CarPlay source for a session without ACTIVATING (Pcm4acClusterSource). */
    static void clusterActivation(String detail) {
        try {
            if (enabled()) log("np activation " + detail);
        } catch (Throwable ignored) {
            // Evidence is optional.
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
