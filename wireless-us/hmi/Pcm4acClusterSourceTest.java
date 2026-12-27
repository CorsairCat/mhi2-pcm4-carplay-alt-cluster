package local.pcm4;

import java.lang.reflect.Constructor;
import java.lang.reflect.Field;
import java.lang.reflect.Method;
import java.lang.reflect.Proxy;
import java.util.ArrayList;
import java.util.List;

import de.audi.app.terminalmode.combi.TerminalModeBapCombi;
import de.audi.app.terminalmode.device.IActiveDeviceStateListener;
import de.audi.app.terminalmode.device.TMDevice;
import de.audi.app.terminalmode.device.TMDeviceID;
import de.audi.app.terminalmode.SmartphoneManager;
import de.audi.atip.interapp.combi.bap.audio.CombiBAPServiceTerminalMode;

/**
 * 0.7.19 cluster source (PatchActivating + Pcm4acClusterSource), run on the
 * patched stock listener: classpath test-classes:out.jar:stock.jar, so the
 * patched TerminalModeBapCombi$ActiveDeviceStateListener from out.jar loads.
 * Usage: Pcm4acClusterSourceTest
 */
public final class Pcm4acClusterSourceTest {
    static final List<String> calls = new ArrayList<>();

    static void check(boolean condition, String what) {
        if (!condition) throw new AssertionError(what + " calls=" + calls);
        System.out.println("ok " + what);
    }

    static TMDevice device(SmartphoneManager.SmartphoneType type) {
        return new TMDevice(new TMDeviceID("test-phone", type));
    }

    static void state(TMDevice device, String name) throws Exception {
        Field field = TMDevice.ConnectionState.class.getField(name);
        Method set = TMDevice.class.getDeclaredMethod("setConnectionState", new Class<?>[] { TMDevice.ConnectionState.class });
        set.setAccessible(true);
        set.invoke(device, new Object[] { field.get(null) });
    }

    /** The stock listener, with a TerminalModeBapCombi whose bapService records every cluster call. */
    @SuppressWarnings("restriction")
    static IActiveDeviceStateListener listener() throws Exception {
        Field unsafeField = Class.forName("sun.misc.Unsafe").getDeclaredField("theUnsafe");
        unsafeField.setAccessible(true);
        Object unsafe = unsafeField.get(null);
        Object combi = unsafe.getClass().getMethod("allocateInstance", Class.class).invoke(unsafe, TerminalModeBapCombi.class);
        Object service = Proxy.newProxyInstance(Pcm4acClusterSourceTest.class.getClassLoader(),
            new Class<?>[] { CombiBAPServiceTerminalMode.class }, (p, m, a) -> {
                StringBuilder s = new StringBuilder(m.getName());
                if (m.getName().equals("updateActiveInfoState") || m.getName().equals("updateActiveSource")) s.append(' ').append(a[0]);
                calls.add(s.toString());
                return null;
            });
        Field bap = TerminalModeBapCombi.class.getDeclaredField("bapService");
        bap.setAccessible(true);
        bap.set(combi, service);
        Class<?> type = Class.forName("de.audi.app.terminalmode.combi.TerminalModeBapCombi$ActiveDeviceStateListener");
        Constructor<?> make = type.getDeclaredConstructor(new Class<?>[] { TerminalModeBapCombi.class });
        make.setAccessible(true);
        return (IActiveDeviceStateListener) make.newInstance(new Object[] { combi });
    }

    static final String[] SOURCE = {
        "updateActiveInfoState 9", "updateActiveSource 37", "updateCurrentStation", "updatePlayPosition", "updateActiveInfoState 9" };

    static boolean sentOnce() {
        if (calls.size() != SOURCE.length) return false;
        for (int i = 0; i < SOURCE.length; i++) if (!calls.get(i).equals(SOURCE[i])) return false;
        return true;
    }

    public static void main(String[] args) throws Exception {
        IActiveDeviceStateListener listener = listener();
        check(listener.getClass().getProtectionDomain().getCodeSource().getLocation().toString().endsWith("out.jar"),
            "the patched listener is the one loaded");

        // Wireless: the first notification is ACTIVE (no ACTIVATING).
        Pcm4acClusterSource.reset();
        calls.clear();
        TMDevice phone = device(SmartphoneManager.SmartphoneType.CARPLAY);
        state(phone, "ACTIVE");
        listener.updateActiveDeviceState(phone);
        check(sentOnce(), "wireless ACTIVE without ACTIVATING: the stock source block runs (source 37)");
        calls.clear();
        listener.updateActiveDeviceState(phone);
        check(calls.isEmpty(), "a second ACTIVE in the same session sends nothing");
        state(phone, "ATTACHED");
        listener.updateActiveDeviceState(phone);
        check(calls.isEmpty(), "session end sends nothing");
        state(phone, "ACTIVE");
        listener.updateActiveDeviceState(phone);
        check(sentOnce(), "the next wireless session sends the source again");

        // The session ends as INVALID (DeviceManager: active device deactivated).
        calls.clear();
        listener.updateActiveDeviceState(TMDevice.INVALID);
        check(calls.isEmpty(), "INVALID device sends nothing");

        // Wired: confirmActivation (ATTACHED), then ACTIVATING, then ACTIVE: stock only, once.
        calls.clear();
        TMDevice wired = device(SmartphoneManager.SmartphoneType.CARPLAY);
        state(wired, "ATTACHED");
        listener.updateActiveDeviceState(wired);
        state(wired, "ACTIVATING");
        listener.updateActiveDeviceState(wired);
        check(sentOnce(), "wired ACTIVATING: the stock block runs once");
        calls.clear();
        state(wired, "ACTIVE");
        listener.updateActiveDeviceState(wired);
        check(calls.isEmpty(), "wired ACTIVE after ACTIVATING: nothing more");

        // Android Auto stays stock.
        calls.clear();
        state(wired, "ATTACHED");
        listener.updateActiveDeviceState(wired);
        TMDevice android = device(SmartphoneManager.SmartphoneType.ANDROIDAUTO2);
        state(android, "ACTIVE");
        listener.updateActiveDeviceState(android);
        check(calls.isEmpty(), "Android Auto ACTIVE without ACTIVATING: stock (nothing)");

        // A null device never throws out of the helper.
        check(!Pcm4acClusterSource.activation(null), "null device: stock");
        System.out.println("Pcm4acClusterSourceTest: all passed");
    }
}
