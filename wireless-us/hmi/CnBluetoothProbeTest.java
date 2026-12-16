package local.pcm4;

import org.dsi.ifc.bluetooth.TrustedDevice;

public final class CnBluetoothProbeTest {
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
        CnBluetoothProbe probe = new CnBluetoothProbe();
        require(probe.observe(new TrustedDevice[] {phone(PHONE, 1)}, 0).address == null, "baseline");
        require(probe.observe(new TrustedDevice[] {phone(PHONE, 5)}, 1) == null, "duplicate/profile change");
        require(probe.observe(new TrustedDevice[] {phone(PHONE, 0)}, 2) == null, "disconnect");
        CnBluetoothProbe.Event event = probe.observe(new TrustedDevice[] {phone(PHONE, 4)}, 3);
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
        CnBluetoothProbe.trustedDevices(new TrustedDevice[] {phone(PHONE, 0)}, 0);
        Class.forName("de.audi.app.bluetooth.core.BluetoothDSIListener");
        System.out.println("PASS: CN Bluetooth baseline, bond, reconnect, cooldown and stock listener verification");
    }
}
