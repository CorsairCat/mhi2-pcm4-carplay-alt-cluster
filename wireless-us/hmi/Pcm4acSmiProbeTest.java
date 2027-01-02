package local.pcm4;

import java.io.InputStream;
import java.io.PrintWriter;
import java.io.StringWriter;
import java.net.URL;
import java.net.URLClassLoader;
import java.util.Enumeration;
import java.util.jar.JarEntry;
import java.util.jar.JarFile;
import org.dsi.ifc.smartphoneintegration.Device;
import org.objectweb.asm.ClassReader;
import org.objectweb.asm.util.CheckClassAdapter;

/** Host check: probe formatting, and type-checked bytecode of every hooked class. */
public final class Pcm4acSmiProbeTest {
    private static final String[] HOOKED = {
        "de/audi/app/terminalmode/dsi/smartphoneintegration/SmartphoneIntegrationDSILifecycleController$SmartphoneIntegrationDSIListener",
        "de/audi/app/terminalmode/device/TMDeviceControl",
        "de/audi/app/terminalmode/device/TMDeviceControl$SM$BaseState$NotDiscoveredState",
        "de/audi/app/terminalmode/device/TMDeviceControl$SM$BaseState$DiscoveredState",
        "de/audi/app/terminalmode/device/TMDeviceControl$SM$BaseState$DiscoveredState$ReadyForConnect",
        "de/audi/app/terminalmode/device/TMDeviceControl$SM$BaseState$DiscoveredState$Busy",
        "de/audi/app/terminalmode/device/TMDeviceControl$SM$BaseState$DiscoveredState$Busy$SubsystemActive$ActivatingSubsystem",
        "de/audi/app/terminalmode/smartphone/carplay/CarPlayDSIManager",
        "de/audi/app/terminalmode/hmi/NewDeviceHMIHandler",
        "de/audi/app/terminalmode/AutomaticDeviceActivator$EventListener",
        "de/audi/app/terminalmode/AutomaticDeviceActivator$LastModeTracker",
        "de/audi/app/terminalmode/smartphone/AbstractDSISmartphoneManager",
        "de/audi/app/terminalmode/SmartphoneManager",
        "de/audi/app/terminalmode/bt/dsi/BTDSIController",
        "de/audi/app/terminalmode/hmi/CurrentPlayingTrackHandler",
        "de/audi/app/terminalmode/combi/TerminalModeBapCombi$AudioStateListener",
    };

    private static void require(boolean result, String message) {
        if (!result) throw new AssertionError(message);
    }

    private static byte[] read(JarFile jar, String name) throws Exception {
        JarEntry entry = jar.getJarEntry(name);
        require(entry != null, "missing " + name);
        try (InputStream stream = jar.getInputStream(entry)) {
            java.io.ByteArrayOutputStream data = new java.io.ByteArrayOutputStream();
            byte[] buffer = new byte[8192];
            for (int size; (size = stream.read(buffer)) != -1;) data.write(buffer, 0, size);
            return data.toByteArray();
        }
    }

    public static void main(String[] args) throws Exception {
        // 0.6.13: our threads wait for HMI startup, with no fallback start.
        java.io.File flag = java.io.File.createTempFile("pcm4-startup", ".flag");
        long t0 = System.currentTimeMillis();
        require(Pcm4acSmiProbe.awaitStartup("test", flag, 500L, 1000L) && System.currentTimeMillis() - t0 < 400, "flag present: no wait");
        require(flag.delete(), "flag removed");
        t0 = System.currentTimeMillis();
        require(!Pcm4acSmiProbe.awaitStartup("test", flag, 500L, 1000L), "flag absent: no start");
        long waited = System.currentTimeMillis() - t0;
        require(waited >= 900 && waited < 3000, "give-up bounded in tests: " + waited);
        final java.io.File late = flag;
        final boolean[] result = new boolean[1];
        Thread waiter = new Thread() { public void run() {
            result[0] = Pcm4acSmiProbe.awaitStartup("test", late, 500L, Long.MAX_VALUE);
        } };
        waiter.start();
        waiter.join(2000);
        require(waiter.isAlive(), "still waiting past the note: no fallback start");
        late.createNewFile();
        waiter.join(3000);
        require(!waiter.isAlive() && result[0], "starts once the flag appears");
        flag.delete();
        require(Pcm4acSmiProbe.STARTUP.getPath().equals("/tmp/startupFinishedFlag") && Pcm4acSmiProbe.STARTUP_FALLBACK_MS == 120000L,
                "startup flag and fallback");
        // 0.8.5: the CarPlay app started flag, written once, on NotDiscovered.enter only.
        require(Pcm4acSmiProbe.appStarted.getPath().equals("/tmp/pcm4-carplay-app-started"), "app started flag path");
        java.io.File app = java.io.File.createTempFile("pcm4-app", ".flag");
        require(app.delete(), "app flag cleared");
        Pcm4acSmiProbe.appStarted = app;
        Pcm4acSmiProbe.appStarted("Discovered.enter");
        require(!app.exists(), "other states do not write the app flag");
        Pcm4acSmiProbe.appStarted("NotDiscovered.enter");
        require(app.isFile(), "NotDiscovered.enter writes the app flag");
        require(app.delete(), "app flag removed");
        Pcm4acSmiProbe.appStarted("NotDiscovered.enter");
        require(!app.exists(), "the app flag is written once per boot");
        String line = Pcm4acSmiProbe.describe(new Device[] {
            new Device(24, "Phone", 2, "12:34:56:78:90:ab", 2), null,
            new Device(25, "", 1, "", 0x22) }, 1);
        require(line.startsWith("dsi discovered valid=1 devices=3 [id=24 type=2 method=0x2 addr=len17:"), line);
        require(line.contains(" named=true] [null] [id=25 type=1 method=0x22 addr=empty named=false]"), line);
        require(!line.contains("12:34") && !line.contains("Phone"), "address or name leaked: " + line);
        require(Pcm4acSmiProbe.address("12:34:56:78:90:ab").equals(Pcm4acSmiProbe.address("12:34:56:78:90:AB")), "case");
        require("dsi discovered valid=0 devices=null".equals(Pcm4acSmiProbe.describe(null, 0)), "null list");
        // A17: the stock popup decides again; a refusal reaches SI in this format.
        require(!Pcm4acWirelessFix.skipPopup(null), "popup must be left to stock");
        String policy = "version=1\nwireless=1\nauto=1\nlast_used=bt:02:00:5E:10:00:01\nknown=bt:11:12:13:14:15:16\ndenied=bt:26:25:24:23:22:21\n";
        require(Pcm4acWirelessFix.knownPhone("bt:02:00:5e:10:00:01", policy) == Pcm4acWirelessFix.KNOWN, "last used phone");
        require(Pcm4acWirelessFix.knownPhone("11-12-13-14-15-16", policy) == Pcm4acWirelessFix.KNOWN, "known phone");
        require(Pcm4acWirelessFix.knownPhone("bt:26:25:24:23:22:21", policy) == Pcm4acWirelessFix.DENIED, "denied phone");
        require(Pcm4acWirelessFix.knownPhone("bt:01:02:03:04:05:06", policy) == Pcm4acWirelessFix.UNKNOWN, "new phone keeps popup");
        require(Pcm4acWirelessFix.knownPhone("bt:02:00:5E:10:00:01", policy.replace("auto=1", "auto=0")) == Pcm4acWirelessFix.NO_AUTO,
                "automatic connection off keeps popup");
        require(Pcm4acWirelessFix.knownPhone("bt:02:00:5E:10:00:01", null) == Pcm4acWirelessFix.NO_POLICY, "no policy keeps popup");
        require(Pcm4acWirelessFix.knownPhone("garbage", policy) == Pcm4acWirelessFix.UNKNOWN, "malformed address");
        require(Pcm4acWirelessFix.knownPhone("bt:02:00:5E:10:00:01", "last_used=bt:02:00:5E:10:00:01\ndenied=bt:02:00:5E:10:00:01\n")
                == Pcm4acWirelessFix.DENIED, "denied wins");
        require("perm=1\naddress=bt:x\n".equals(Pcm4acWirelessFix.refusalText("bt:x", true)), "refusal text");
        require("perm=0\naddress=\n".equals(Pcm4acWirelessFix.refusalText(null, false)), "refusal without address");
        // Entry points never throw, with or without the trial flag.
        Pcm4acSmiProbe.devices(null, 0);
        Pcm4acSmiProbe.connection(24, 1, 2, 1);
        Pcm4acSmiProbe.dsiState(1);
        Pcm4acSmiProbe.mark("ReadyForConnect.enter");
        Pcm4acSmiProbe.fix("test");

        // Only WLAN CarPlay records are treated as wireless; wired and non-CarPlay stay stock.
        Pcm4acWirelessFix.devices(new Device[] {
            new Device(24, "Phone", 2, "wlan-carplay", 2), new Device(25, "Phone", 1, "usb-carplay", 2),
            new Device(26, "Phone", 2, "wlan-android", 8), null });
        Pcm4acWirelessFix.devices(null);
        // r6: "listed" follows SI's latest list; null lists change nothing.
        require(Pcm4acWirelessFix.isListed("wlan-carplay") && !Pcm4acWirelessFix.isListed("usb-carplay"), "latest list");
        Pcm4acWirelessFix.devices(new Device[0]);
        require(!Pcm4acWirelessFix.isListed("wlan-carplay") && Pcm4acWirelessFix.isWirelessAddress("wlan-carplay"),
            "an empty list means the phone is gone, but it stays a wireless address");
        Pcm4acWirelessFix.devices(null);
        require(!Pcm4acWirelessFix.isListed("wlan-carplay"), "null list keeps the last one");
        Pcm4acWirelessFix.devices(new Device[] { new Device(24, "Phone", 2, "wlan-carplay", 2) });
        require(Pcm4acWirelessFix.isListed("wlan-carplay"), "relisted");
        require(Pcm4acWirelessFix.isWirelessAddress("wlan-carplay"), "WLAN CarPlay not recognised");
        require(Pcm4acWirelessFix.releaseEnded(true, false, false), "ended wireless entry kept active");
        require(!Pcm4acWirelessFix.releaseEnded(false, false, false), "wireless phone being admitted deactivated");
        require(!Pcm4acWirelessFix.releaseEnded(true, true, false), "live wireless session deactivated");
        require(!Pcm4acWirelessFix.releaseEnded(true, false, true), "held CONNECTED deactivated");
        require(!Pcm4acWirelessFix.isWirelessAddress("usb-carplay") && !Pcm4acWirelessFix.isWirelessAddress("wlan-android")
            && !Pcm4acWirelessFix.isWirelessAddress(null), "non-wireless device treated as wireless");
        require(Pcm4acWirelessFix.activationTimeout(10000L, null) == 10000L, "non-wireless activation timeout changed");
        require(Pcm4acWirelessFix.WIRELESS_ACTIVATION_MS == 30000L, "wireless activation timeout");
        require(Pcm4acWirelessFix.dropsConnected("NotDiscoveredState") && Pcm4acWirelessFix.dropsConnected("NotSupportedState")
            && !Pcm4acWirelessFix.dropsConnected("ReadyForConnect") && !Pcm4acWirelessFix.dropsConnected("Connecting")
            && !Pcm4acWirelessFix.dropsConnected("ActivatingSubsystem") && !Pcm4acWirelessFix.dropsConnected("Active"),
            "connected-dropping state classification");
        // Null inputs never throw and keep stock behaviour.
        Pcm4acWirelessFix.observe(null, null, 1);
        Pcm4acWirelessFix.readyEntered(null);
        require(!Pcm4acWirelessFix.resumeLive(null) && !Pcm4acWirelessFix.skipPopup(null), "null device handled");
        // 0.6.12: no hold without a wireless phone whose popup is open.
        require(!Pcm4acWirelessFix.holdConnected(null) && !Pcm4acWirelessFix.awaitingUser(null), "null device never held");
        require(Pcm4acWirelessFix.ASK_HOLD_MS == 300000L, "popup hold limit");
        Pcm4acWirelessFix.dsi(null, true);
        Pcm4acSmiProbe.npTrack(null);
        Pcm4acSmiProbe.npPosition();
        Pcm4acSmiProbe.npFocus(true);
        require(Pcm4acSmiProbe.length(null).equals("null") && Pcm4acSmiProbe.length("abc").equals("3"), "Now Playing field lengths");
        require(!Pcm4acWirelessFix.staleGone(null), "stale device-gone check must keep stock for unknown devices");

        // args: callback add-on jar, stock jar
        try (JarFile addon = new JarFile(args[0])) {
            ClassLoader loader = new URLClassLoader(new URL[] {
                new java.io.File(args[0]).toURI().toURL(), new java.io.File(args[1]).toURI().toURL() }, null);
            int hooked = 0;
            for (String name : HOOKED) {
                byte[] data = read(addon, name + ".class");
                String text = new String(data, "ISO-8859-1");
                require(text.contains("local/pcm4/Pcm4acSmiProbe") || text.contains("local/pcm4/Pcm4acWirelessFix")
                        || text.contains("local/pcm4/Pcm4acBluetoothProbe"), "no hook in " + name);
                if (name.endsWith("BTDSIController")) {
                    require(text.contains("subscribe") && text.contains("trustedDevices"), "trusted devices not routed in " + name);
                }
                if (name.indexOf("AutomaticDeviceActivator") >= 0) require(text.contains("autoDeactivate"), "deactivate not routed in " + name);
                if (name.endsWith("DiscoveredState$Busy")) require(text.contains("staleGone"), "stale device-gone not routed in " + name);
                if (name.endsWith("BTDSIController")) require(text.contains("reconnectIndicator") && text.contains("btState"), "r6 Bluetooth evidence not routed");
                if (name.endsWith("CurrentPlayingTrackHandler")) require(text.contains("npTrack") && text.contains("npPosition"), "Now Playing page not routed");
                if (name.endsWith("TerminalModeBapCombi$AudioStateListener")) require(text.contains("npFocus"), "cluster audio focus not routed");
                if (name.indexOf("ActivatingSubsystem") >= 0) require(text.contains("activationTimeout"), "activation timeout not routed in " + name);
                require((data[7] & 255) == 48, "J9 needs Java 1.4 (major 48) for " + name);
                StringWriter errors = new StringWriter();
                CheckClassAdapter.verify(new ClassReader(data), loader, false, new PrintWriter(errors));
                require(errors.toString().isEmpty(), name + ":\n" + errors);
                hooked++;
            }
            int probes = 0;
            for (Enumeration<JarEntry> e = addon.entries(); e.hasMoreElements();) {
                String entry = e.nextElement().getName();
                if (entry.startsWith("local/pcm4/Pcm4acSmiProbe") || entry.startsWith("local/pcm4/Pcm4acWirelessFix")) probes++;
            }
            require(hooked == 16 && probes == 2, "hooked=" + hooked + " probes=" + probes);
            byte[] bt = read(addon, "local/pcm4/Pcm4acBluetoothProbe.class");
            byte[] later = read(addon, "local/pcm4/Pcm4acBluetoothProbe$Later.class");  // 0.6.13: after HMI startup
            require(new String(later, "ISO-8859-1").contains("trusted-device notification requested via terminalmode")
                    && new String(later, "ISO-8859-1").contains("awaitStartup")
                    && (bt[7] & 255) == 48 && (later[7] & 255) == 48, "updated Java 1.4 Bluetooth probe helper");
        }
        System.out.println("PASS: CN SMI probe and wireless fix, no address/name leak, 16 hooked stock classes type-check");
    }
}
