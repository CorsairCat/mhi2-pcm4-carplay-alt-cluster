package local.pcm4;

import de.audi.atip.hmi.model.AbstractModelBank;
import de.audi.atip.log.NullLogChannel;
import de.audi.atip.interapp.combi.bap.navi.CombiBAPServiceNavi;
import java.lang.reflect.Proxy;

/** Only the host harness supplies the logging factory normally set by HMI startup. */
public final class JPRouteTest {
    public static void main(String[] args) throws Throwable {
        AbstractModelBank.initLogging(name -> NullLogChannel.getInstance());
        int[] calls = new int[1];
        CombiBAPServiceNavi svc = (CombiBAPServiceNavi)Proxy.newProxyInstance(
            JPRouteTest.class.getClassLoader(), new Class[] { CombiBAPServiceNavi.class },
            (proxy, method, argv) -> {
                if (method.getName().equals("updateRGAborted")) ++calls[0];
                return null;
            });
        TbtGate gate = new TbtGate(svc);
        gate.updateRGAborted();
        gate.own();
        gate.updateRGAborted();
        if (calls[0]!=1 || gate.dropped!=1) throw new AssertionError("abort while owned");
        gate.release();
        gate.updateRGAborted();
        if (calls[0]!=2) throw new AssertionError("abort after release");
        System.out.println("PASS: JP route-abort ownership");
        ClusterTbtTest.main(args);
    }
}
