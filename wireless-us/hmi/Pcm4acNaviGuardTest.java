package local.pcm4;

import de.audi.app.terminalmode.statemachine.Application;
import de.audi.app.terminalmode.statemachine.ApplicationOwner;
import de.audi.app.terminalmode.statemachine.IStateHandler;
import de.audi.app.terminalmode.statemachine.TMState;
import java.io.File;
import java.lang.reflect.InvocationHandler;
import java.lang.reflect.Method;
import java.lang.reflect.Proxy;

/** 0.8.5: Pcm4acNaviGuard decisions (switch, ownership, limit). Run with the stock jar on the class path. */
public final class Pcm4acNaviGuardTest {
    private static void require(boolean ok, String what) {
        if (!ok) throw new AssertionError(what);
    }

    static int stops;

    static final Runnable STOP = new Runnable() {
        public void run() {
            synchronized (Pcm4acNaviGuardTest.class) {
                stops++;
                Pcm4acNaviGuardTest.class.notifyAll();
            }
        }
    };

    static IStateHandler handler(final TMState state) {
        return (IStateHandler) Proxy.newProxyInstance(IStateHandler.class.getClassLoader(),
            new Class[] { IStateHandler.class }, new InvocationHandler() {
                public Object invoke(Object proxy, Method method, Object[] args) {
                    return method.getName().equals("getCurrentState") ? state : null;
                }
            });
    }

    static int waitStops(int want) throws InterruptedException {
        long end = System.currentTimeMillis() + 2000;
        synchronized (Pcm4acNaviGuardTest.class) {
            while (stops < want && System.currentTimeMillis() < end) Pcm4acNaviGuardTest.class.wait(100);
            return stops;
        }
    }

    public static void main(String[] args) throws Exception {
        require(Pcm4acNaviGuard.enabledFile.getPath().equals("/mnt/persist/pcm4-wireless/startup-before-navi.enabled"),
                "switch path");
        File on = File.createTempFile("pcm4-before-navi", ".enabled");
        File off = new File(on.getPath() + ".missing");
        TMState device = new TMState();
        device.setOwnerForApplication(Application.NAVI, ApplicationOwner.DEVICE);
        TMState car = new TMState();
        car.setOwnerForApplication(Application.NAVI, ApplicationOwner.MAINUNIT);

        // Stock start-up order (no switch): never acts.
        Pcm4acNaviGuard.reset();
        Pcm4acNaviGuard.enabledFile = off;
        Pcm4acNaviGuard.handlerForTest(handler(device));
        Pcm4acNaviGuard.check(STOP, true, "test");
        Thread.sleep(200);
        require(Pcm4acNaviGuard.stops() == 0 && stops == 0, "switch off: no stop");

        // Before navigation, the car owns navigation: no stop.
        Pcm4acNaviGuard.reset();
        Pcm4acNaviGuard.enabledFile = on;
        Pcm4acNaviGuard.handlerForTest(handler(car));
        Pcm4acNaviGuard.check(STOP, true, "test");
        Thread.sleep(200);
        require(stops == 0, "car owns navigation: no stop");

        // No state handler recorded yet: no stop.
        Pcm4acNaviGuard.reset();
        Pcm4acNaviGuard.check(STOP, true, "test");
        Thread.sleep(200);
        require(stops == 0, "no handler: no stop");

        // CarPlay owns navigation, route guidance off: no stop.
        Pcm4acNaviGuard.handlerForTest(handler(device));
        Pcm4acNaviGuard.check(STOP, false, "test");
        Thread.sleep(200);
        require(stops == 0, "route guidance off: no stop");

        // CarPlay owns navigation and the built-in route guidance is on: stock stop, at most 3 per boot.
        for (int i = 0; i < 5; i++) Pcm4acNaviGuard.check(STOP, true, "test");
        require(waitStops(3) == 3, "three stops: " + stops);
        Thread.sleep(200);
        require(stops == 3 && Pcm4acNaviGuard.stops() == Pcm4acNaviGuard.MAX_STOPS, "limit 3: " + stops);

        // A null stop or a throwing one never escapes.
        Pcm4acNaviGuard.reset();
        Pcm4acNaviGuard.handlerForTest(handler(device));
        Pcm4acNaviGuard.check(null, true, "test");
        Pcm4acNaviGuard.routeGuidance(null, true);
        Pcm4acNaviGuard.serviceAdded(null, "not a service");
        Pcm4acNaviGuard.handler("not a handler");
        require(on.delete(), "cleanup");
        System.out.println("Pcm4acNaviGuardTest OK");
    }
}
