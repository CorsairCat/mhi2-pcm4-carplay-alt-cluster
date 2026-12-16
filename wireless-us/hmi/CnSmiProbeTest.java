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
public final class CnSmiProbeTest {
    private static final String[] HOOKED = {
        "de/audi/app/terminalmode/dsi/smartphoneintegration/SmartphoneIntegrationDSILifecycleController$SmartphoneIntegrationDSIListener",
        "de/audi/app/terminalmode/device/TMDeviceControl",
        "de/audi/app/terminalmode/device/TMDeviceControl$SM$BaseState$NotDiscoveredState",
        "de/audi/app/terminalmode/device/TMDeviceControl$SM$BaseState$DiscoveredState",
        "de/audi/app/terminalmode/device/TMDeviceControl$SM$BaseState$DiscoveredState$ReadyForConnect",
        "de/audi/app/terminalmode/device/TMDeviceControl$SM$BaseState$DiscoveredState$Busy$SubsystemActive$ActivatingSubsystem",
        "de/audi/app/terminalmode/smartphone/carplay/CarPlayDSIManager",
        "de/audi/app/terminalmode/hmi/NewDeviceHMIHandler",
        "de/audi/app/terminalmode/AutomaticDeviceActivator$EventListener",
        "de/audi/app/terminalmode/AutomaticDeviceActivator$LastModeTracker",
        "de/audi/app/terminalmode/smartphone/AbstractDSISmartphoneManager",
        "de/audi/app/terminalmode/SmartphoneManager",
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
        String line = CnSmiProbe.describe(new Device[] {
            new Device(24, "Phone", 2, "12:34:56:78:90:ab", 2), null,
            new Device(25, "", 1, "", 0x22) }, 1);
        require(line.startsWith("dsi discovered valid=1 devices=3 [id=24 type=2 method=0x2 addr=len17:"), line);
        require(line.contains(" named=true] [null] [id=25 type=1 method=0x22 addr=empty named=false]"), line);
        require(!line.contains("12:34") && !line.contains("Phone"), "address or name leaked: " + line);
        require(CnSmiProbe.address("12:34:56:78:90:ab").equals(CnSmiProbe.address("12:34:56:78:90:AB")), "case");
        require("dsi discovered valid=0 devices=null".equals(CnSmiProbe.describe(null, 0)), "null list");
        // Entry points never throw, with or without the trial flag.
        CnSmiProbe.devices(null, 0);
        CnSmiProbe.connection(24, 1, 2, 1);
        CnSmiProbe.dsiState(1);
        CnSmiProbe.mark("ReadyForConnect.enter");
        CnSmiProbe.fix("test");

        // Only WLAN CarPlay records are treated as wireless; wired and non-CarPlay stay stock.
        CnWirelessFix.devices(new Device[] {
            new Device(24, "Phone", 2, "wlan-carplay", 2), new Device(25, "Phone", 1, "usb-carplay", 2),
            new Device(26, "Phone", 2, "wlan-android", 8), null });
        CnWirelessFix.devices(null);
        require(CnWirelessFix.isWirelessAddress("wlan-carplay"), "WLAN CarPlay not recognised");
        require(!CnWirelessFix.isWirelessAddress("usb-carplay") && !CnWirelessFix.isWirelessAddress("wlan-android")
            && !CnWirelessFix.isWirelessAddress(null), "non-wireless device treated as wireless");
        require(CnWirelessFix.activationTimeout(10000L, null) == 10000L, "non-wireless activation timeout changed");
        require(CnWirelessFix.WIRELESS_ACTIVATION_MS == 30000L, "wireless activation timeout");
        require(CnWirelessFix.dropsConnected("NotDiscoveredState") && CnWirelessFix.dropsConnected("NotSupportedState")
            && !CnWirelessFix.dropsConnected("ReadyForConnect") && !CnWirelessFix.dropsConnected("Connecting")
            && !CnWirelessFix.dropsConnected("ActivatingSubsystem") && !CnWirelessFix.dropsConnected("Active"),
            "connected-dropping state classification");
        // Null inputs never throw and keep stock behaviour.
        CnWirelessFix.observe(null, null, 1);
        CnWirelessFix.readyEntered(null);
        require(!CnWirelessFix.resumeLive(null) && !CnWirelessFix.skipPopup(null), "null device handled");
        CnWirelessFix.dsi(null, true);

        // args: callback add-on jar, stock jar
        try (JarFile addon = new JarFile(args[0])) {
            ClassLoader loader = new URLClassLoader(new URL[] {
                new java.io.File(args[0]).toURI().toURL(), new java.io.File(args[1]).toURI().toURL() }, null);
            int hooked = 0;
            for (String name : HOOKED) {
                byte[] data = read(addon, name + ".class");
                String text = new String(data, "ISO-8859-1");
                require(text.contains("local/pcm4/CnSmiProbe") || text.contains("local/pcm4/CnWirelessFix"), "no hook in " + name);
                if (name.indexOf("AutomaticDeviceActivator") >= 0) require(text.contains("autoDeactivate"), "deactivate not routed in " + name);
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
                if (entry.startsWith("local/pcm4/CnSmiProbe") || entry.startsWith("local/pcm4/CnWirelessFix")) probes++;
            }
            require(hooked == 12 && probes == 2, "hooked=" + hooked + " probes=" + probes);
        }
        System.out.println("PASS: CN SMI probe and wireless fix, no address/name leak, 12 hooked stock classes type-check");
    }
}
