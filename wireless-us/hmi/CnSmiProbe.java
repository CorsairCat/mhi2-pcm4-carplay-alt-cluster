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
public final class CnSmiProbe {
    private static final File ENABLED = new File("/mnt/app/root/pcm4-wireless/cn-hmi-callback");
    private static final File LOG = new File("/tmp/pcm4-smi-callback.log");
    private static final long LIMIT = 32768L;

    static {
        // Unconditional, once per HMI start: tells "hooked classes never ran"
        // apart from "trial flag not visible to the HMI user" (A11 had no lines).
        try {
            boolean enabled = false;
            String detail = "";
            try {
                enabled = ENABLED.isFile();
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

    private CnSmiProbe() {
    }

    /** SmartphoneIntegrationDSIListener.updateDiscoveredDevices. */
    public static void devices(Device[] devices, int valid) {
        try {
            if (ENABLED.isFile()) log(describe(devices, valid));
        } catch (Throwable ignored) {
            // Keep the stock DSI notification independent of the optional trial.
        }
    }

    /** SmartphoneIntegrationDSIListener.updateDeviceConnectionState. */
    public static void connection(int device, int state, int method, int valid) {
        try {
            if (ENABLED.isFile()) {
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
            if (ENABLED.isFile()) log("tm device dsi-state=" + state);
        } catch (Throwable ignored) {
            // Evidence is optional.
        }
    }

    /** Entry of a TMDeviceControl state method or CarPlayDSIManager.activate. */
    public static void mark(String tag) {
        try {
            if (ENABLED.isFile()) log("tm " + tag);
        } catch (Throwable ignored) {
            // Evidence is optional.
        }
    }

    /** A CnWirelessFix decision. */
    public static void fix(String text) {
        try {
            if (ENABLED.isFile()) log("fix " + text);
        } catch (Throwable ignored) {
            // Evidence is optional.
        }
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
