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
            log("smi probe class loaded enabled=" + enabled + detail
                    + " vm=" + System.getProperty("java.vm.version"));
        } catch (Throwable ignored) {
            // Evidence is optional.
        }
    }

    private Pcm4acSmiProbe() {
    }

    /** SmartphoneIntegrationDSIListener.updateDiscoveredDevices. */
    public static void devices(Device[] devices, int valid) {
        try {
            if (enabled()) log(describe(devices, valid));
        } catch (Throwable ignored) {
            // Keep the stock DSI notification independent of the optional trial.
        }
    }

    /** SmartphoneIntegrationDSIListener.updateDeviceConnectionState. */
    public static void connection(int device, int state, int method, int valid) {
        // 0.6.16: a CarPlay session (wired or wireless) ends the pairing window.
        Pcm4acPairWindow.connection(device, state, valid);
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

    /** Entry of a TMDeviceControl state method or CarPlayDSIManager.activate. */
    public static void mark(String tag) {
        try {
            if (enabled()) log("tm " + tag);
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
     *  track labels). Field lengths only, never the text. First and every 30th. */
    public static void npTrack(de.audi.app.terminalmode.events.TrackDataChangedEvent event) {
        try {
            int n = ++npTracks;
            if ((n == 1 || n % 30 == 0) && enabled()) {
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
