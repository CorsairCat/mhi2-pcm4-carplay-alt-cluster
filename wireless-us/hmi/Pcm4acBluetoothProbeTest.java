package local.pcm4;

import org.dsi.ifc.bluetooth.TrustedDevice;

public final class Pcm4acBluetoothProbeTest {
    private static final String PHONE = "12:34:56:78:90:AB";
    private static final String SECOND = "13:34:56:78:90:AB";
    private static final String THIRD = "14:34:56:78:90:AB";

    private static TrustedDevice phone(String address, int profiles) {
        TrustedDevice phone = new TrustedDevice();
        phone.deviceAddress = address;
        phone.activeServiceTypes = profiles;
        return phone;
    }

    private static void require(boolean result, String message) {
        if (!result) throw new AssertionError(message);
    }

    public static void main(String[] args) throws Exception {
        Pcm4acBluetoothProbe probe = new Pcm4acBluetoothProbe();
        // 0.6.12: a phone connected at the baseline is dialled; an idle or several are not.
        Pcm4acBluetoothProbe idle = new Pcm4acBluetoothProbe();
        require(idle.observe(new TrustedDevice[] {phone(PHONE, 0)}, 0).address == null, "idle baseline");
        Pcm4acBluetoothProbe two = new Pcm4acBluetoothProbe();
        require(two.observe(new TrustedDevice[] {phone(PHONE, 1), phone(SECOND, 4)}, 0).address == null, "two connected");
        Pcm4acBluetoothProbe.Event start = probe.observe(new TrustedDevice[] {phone(PHONE, 1)}, 0);
        require(PHONE.equals(start.address) && start.reason.equals("connected at startup"), "connected at startup");
        require(probe.observe(new TrustedDevice[] {phone(PHONE, 5)}, 1) == null, "duplicate/profile change");
        require(probe.observe(new TrustedDevice[] {phone(PHONE, 0)}, 2) == null, "disconnect");
        Pcm4acBluetoothProbe.Event event = probe.observe(new TrustedDevice[] {phone(PHONE, 4)}, 3);
        require(PHONE.equals(event.address) && "reconnect".equals(event.reason), "reconnect");
        require(probe.observe(new TrustedDevice[] {phone(PHONE, 0)}, 4) == null, "second disconnect");
        require(probe.observe(new TrustedDevice[] {phone(PHONE, 1)}, 5) == null, "reconnect cooldown");
        event = probe.observe(new TrustedDevice[] {phone(PHONE, 1), phone("13-34-56-78-90-ab", 0)}, 6);
        require(SECOND.equals(event.address) && "new bond".equals(event.reason), "bond before profiles start");
        require(probe.observe(new TrustedDevice[] {phone(PHONE, 1), phone(SECOND, 4)}, 7) == null, "bond duplicates");
        require(probe.observe(new TrustedDevice[] {phone(PHONE, 0), phone(SECOND, 4)}, 20004) == null,
                "disconnect after cooldown");
        require(PHONE.equals(probe.observe(new TrustedDevice[] {phone(PHONE, 1), phone(SECOND, 4)}, 20005).address),
                "reconnect after cooldown");
        require(probe.observe(new TrustedDevice[] {phone(PHONE, 1), phone(SECOND, 4), phone("invalid", 0)}, 20006) == null,
                "malformed address");
        require(probe.observe(new TrustedDevice[] {phone(PHONE, 1), phone(THIRD, 0),
                phone("15:34:56:78:90:AB", 1)}, 20007).address == null, "ambiguous event");
        Pcm4acBluetoothProbe.trustedDevices(new TrustedDevice[] {phone(PHONE, 0)}, 0);
        // r6: profile masks are logged without addresses; a deletion counts only
        // after Bluetooth has been ON for the settle time.
        Pcm4acBluetoothProbe tracker = new Pcm4acBluetoothProbe();
        StringBuffer notes = new StringBuffer();
        require(tracker.track(new TrustedDevice[] {phone(PHONE, 2)}, 100, notes).length == 0
                && notes.toString().equals("phone #1 profiles 0x- -> 0x2\n"), "mask baseline " + notes);
        notes.setLength(0);
        require(tracker.track(new TrustedDevice[] {phone(PHONE, 2), phone(SECOND, 0)}, 150, notes).length == 0
                && notes.toString().equals("phone #2 profiles 0x- -> 0x0\n"), "second phone " + notes);
        notes.setLength(0);
        require(tracker.track(new TrustedDevice[] {phone(PHONE, 0), phone(SECOND, 0)}, 160, notes).length == 0
                && notes.toString().equals("phone #1 profiles 0x2 -> 0x0\n"), "mask change " + notes);
        require(tracker.track(new TrustedDevice[] {phone(PHONE, 0)}, 200, notes).length == 0,
                "no forget while the Bluetooth state is unknown");
        tracker.onSince = 1000;
        require(tracker.track(new TrustedDevice[] {phone(PHONE, 0), phone(SECOND, 0)}, 1100, notes).length == 0, "baseline after ON");
        require(tracker.track(new TrustedDevice[] {phone(PHONE, 0)}, 5000, notes).length == 0, "no forget before the settle time");
        require(tracker.track(new TrustedDevice[] {phone(PHONE, 0), phone(SECOND, 0)}, 5100, notes).length == 0, "back");
        String[] gone = tracker.track(new TrustedDevice[] {phone(PHONE, 0)}, 11000 + Pcm4acBluetoothProbe.FORGET_SETTLE_MS, notes);
        require(gone.length == 1 && SECOND.equals(gone[0]), "deleted phone reported once");
        require(tracker.track(new TrustedDevice[] {phone(PHONE, 0)}, 30000, notes).length == 0, "not reported twice");
        tracker.onSince = -1;
        require(tracker.track(new TrustedDevice[] {}, 40000, notes).length == 0
                && tracker.track(new TrustedDevice[] {phone(PHONE, 0)}, 41000, notes).length == 0, "Bluetooth off is not a deletion");
        // The list delivered before the Bluetooth state still is the baseline.
        Pcm4acBluetoothProbe early = new Pcm4acBluetoothProbe();
        require(early.track(new TrustedDevice[] {phone(PHONE, 0), phone(SECOND, 0)}, 0, notes).length == 0, "early list");
        early.onSince = 100;
        gone = early.track(new TrustedDevice[] {phone(PHONE, 0)}, 100 + Pcm4acBluetoothProbe.FORGET_SETTLE_MS, notes);
        require(gone.length == 1 && SECOND.equals(gone[0]), "delete after an early baseline");
        require("1234567890AB".equals(Pcm4acBluetoothProbe.strip(PHONE)), "strip");
        Pcm4acBluetoothProbe.btState(1, 1);
        Pcm4acBluetoothProbe.session("1234567890AB", true);
        Pcm4acBluetoothProbe.session(null, false);
        Pcm4acBluetoothProbe.reconnectIndicator(new org.dsi.ifc.bluetooth.ReconnectInfo(1, new String[] {"x"}, new int[] {2}), 1);
        final java.util.Vector subscribed = new java.util.Vector();
        final Object[] who = new Object[1];
        org.dsi.ifc.base.DSIBase base = (org.dsi.ifc.base.DSIBase) java.lang.reflect.Proxy.newProxyInstance(
                Pcm4acBluetoothProbeTest.class.getClassLoader(), new Class[] {org.dsi.ifc.base.DSIBase.class},
                new java.lang.reflect.InvocationHandler() {
                    public Object invoke(Object self, java.lang.reflect.Method method, Object[] args) {
                        if ("setNotification".equals(method.getName()) && args.length == 2
                                && args[0] instanceof Integer) {
                            subscribed.addElement(args[0]);
                            who[0] = args[1];
                        }
                        return null;
                    }
                });
        org.dsi.ifc.base.DSIListener listener = (org.dsi.ifc.base.DSIListener) java.lang.reflect.Proxy.newProxyInstance(
                Pcm4acBluetoothProbeTest.class.getClassLoader(), new Class[] {org.dsi.ifc.base.DSIListener.class},
                new java.lang.reflect.InvocationHandler() {
                    public Object invoke(Object self, java.lang.reflect.Method method, Object[] args) {
                        return null;
                    }
                });
        require(Pcm4acBluetoothProbe.request(base, listener) && subscribed.contains(new Integer(6)) && who[0] == listener,
                "trusted-device subscription");
        require(subscribed.contains(new Integer(9)), "Bluetooth name subscription (A20)");
        require(subscribed.contains(new Integer(10)), "reconnect indicator subscription (r6)");
        Pcm4acBluetoothProbe.userFriendlyName("Name", 1); // add-on disabled here: must not throw
        // The patched terminalmode controller forwards the name (bytecode check).
        java.io.InputStream in = Pcm4acBluetoothProbeTest.class.getClassLoader()
            .getResourceAsStream("de/audi/app/terminalmode/bt/dsi/BTDSIController.class");
        byte[] cls = new byte[200000];
        int n = 0, r;
        while ((r = in.read(cls, n, cls.length - n)) > 0) n += r;
        require(new String(cls, 0, n, "ISO-8859-1").indexOf("userFriendlyName") >= 0,
                "BTDSIController.updateUserFriendlyName hook");
        require(!Pcm4acBluetoothProbe.request(null, listener) && !Pcm4acBluetoothProbe.request(base, null), "null subscription");
        Pcm4acBluetoothProbe.subscribe(null, listener);
        subscribed.removeAllElements();
        Pcm4acBluetoothProbe.subscribe(base, listener);
        // 0.6.13: subscribe() never calls DSI on the caller's (stock startup) thread.
        require(subscribed.isEmpty(), "no setNotification on the addDSIService thread");
        require(Class.forName("local.pcm4.Pcm4acBluetoothProbe$Later") != null, "deferred subscription class");
        require(new java.util.jar.JarFile(args[0]).getJarEntry("local/pcm4/Pcm4acBluetoothProbe$Later.class") != null, "deferred subscription class in the add-on");
        Class.forName("de.audi.app.bluetooth.core.BluetoothDSIListener");
        System.out.println("PASS: CN Bluetooth baseline, bond, reconnect, cooldown and stock listener verification, trusted-device subscription, Bluetooth name hook");
    }
}
