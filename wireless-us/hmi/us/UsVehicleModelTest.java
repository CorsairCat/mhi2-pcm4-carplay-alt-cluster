package local.pcm4;

import java.lang.reflect.InvocationHandler;
import java.lang.reflect.Method;
import java.lang.reflect.Proxy;

/**
 * Runs the stock com.elektrobit.hmi.widgets.core.CarModelAndTypeMapper.init
 * of the stock.jar on the class path over a grid of sys consts 466 (class),
 * 467 (derivate) and 468 (supplement), and checks that Pcm4acVehicleData.modelName
 * names every car type the stock mapper picks. Region-neutral: run it with the
 * CN classes on the CN stock.jar and with the US classes on the US stock.jar.
 *
 *   java -cp tests:classes:stock.jar local.pcm4.UsVehicleModelTest MAX_TYPE
 *
 * MAX_TYPE is the highest CAR_TYPE_* the stock mapper may return (CN 15, US 20).
 * Combinations the mapper leaves at its default 0 are skipped (except 4/4,
 * where 0 is the explicit Cayman), and so is the Panamera (class 6, derivate
 * 2 or 3), which the mapper files under the 911 and Pcm4acVehicleData names itself.
 */
public final class UsVehicleModelTest {
    /** Name Pcm4acVehicleData must give for each stock CAR_TYPE_* value. */
    static final String[] NAMES = {
        "Cayman", "Boxster", "Macan", "Macan", "911 Cabriolet", "911", "911 Turbo Cabriolet", "911 Turbo",
        "911 Targa", "Cayenne", "Cayenne Turbo", "911 GT3", "911 GT2 RS", "911 GT3 RS", "Cayman GT4",
        "911 GT3 Touring", "911 Speedster", "Boxster Spyder", "Cayman GT4 RS", "Boxster", "Cayman",
    };
    static final String[] CONSTANTS = {
        "CAR_TYPE_CAYMAN", "CAR_TYPE_BOXSTER", "CAR_TYPE_MACAN_SPORT", "CAR_TYPE_MACAN_TURBO",
        "CAR_TYPE_911_SPORT_CABRIO", "CAR_TYPE_911_SPORT_COUPE", "CAR_TYPE_911_TURBO_CABRIO",
        "CAR_TYPE_911_TURBO_COUPE", "CAR_TYPE_911_TARGA", "CAR_TYPE_CAYENNE_SPORT", "CAR_TYPE_CAYENNE_TURBO",
        "CAR_TYPE_GT3II", "CAR_TYPE_911_GT2RS", "CAR_TYPE_911_GT3RS", "CAR_TYPE_CAYMAN_GT4",
        "CAR_TYPE_911_GT3_TOURING", "CAR_TYPE_911_SPEEDSTER", "CAR_TYPE_982_BOXSTER_SPYDER",
        "CAR_TYPE_CAYMAN_GT4RS", "CAR_TYPE_BOXSTER_SIX", "CAR_TYPE_CAYMAN_SIX",
    };

    static int[] consts = new int[3];

    /** The mapper logs through IWidgetLog, whose channels come from Widget.framework. */
    static final class Quiet extends de.audi.atip.log.LogChannel {
        public void log(int l, String f, Object a, Object b, Object c, Object d, long x, long y, long z, int n, Throwable t) {}
        public void log(int l, int f, Object a, Object b, Object c, Object d, long x, long y, long z, int n, Throwable t) {}
    }

    public static void main(String[] args) throws Exception {
        int maxType = Integer.parseInt(args[0]);
        Class mapper = Class.forName("com.elektrobit.hmi.widgets.core.CarModelAndTypeMapper");
        // The stock constants must mean what NAMES says, and the mapper must have exactly maxType + 1 types.
        int declared = 0;
        for (int i = 0; i < CONSTANTS.length; i++) {
            try {
                int value = mapper.getField(CONSTANTS[i]).getInt(null);
                if (value != i) throw new AssertionError(CONSTANTS[i] + " = " + value);
                declared++;
            } catch (NoSuchFieldException absent) {
                if (i <= maxType) throw new AssertionError("missing " + CONSTANTS[i]);
            }
        }
        if (declared != maxType + 1) throw new AssertionError("stock declares " + declared + " car types");
        Class framework = Class.forName("de.audi.atip.base.IFrameworkAccess");
        Object access = Proxy.newProxyInstance(mapper.getClassLoader(), new Class[] { framework },
            new InvocationHandler() {
                public Object invoke(Object proxy, Method m, Object[] a) {
                    if (m.getName().equals("getSysConst")) {
                        int id = ((Integer) a[0]).intValue();
                        return Integer.valueOf(id >= 466 && id <= 468 ? consts[id - 466] : 0);
                    }
                    Class r = m.getReturnType();
                    if (r == de.audi.atip.log.LogChannel.class) return new Quiet();
                    if (r == Boolean.TYPE) return Boolean.FALSE;
                    if (r == Integer.TYPE) return Integer.valueOf(0);
                    if (r == Long.TYPE) return Long.valueOf(0);
                    return null;
                }
            });
        com.elektrobit.hmi.widgets.core.Widget.framework = (de.audi.atip.base.IFrameworkAccess) access;
        Object instance = mapper.getConstructor(new Class[] { framework }).newInstance(new Object[] { access });
        Method init = mapper.getMethod("init", new Class[0]);
        java.lang.reflect.Field mapped = mapper.getDeclaredField("mappedCarType");
        mapped.setAccessible(true);
        boolean[] seen = new boolean[maxType + 1];
        int checked = 0;
        for (int cls = 0; cls <= 9; cls++) for (int der = 0; der <= 9; der++) for (int sup = 0; sup <= 9; sup++) {
            consts[0] = cls; consts[1] = der; consts[2] = sup;
            init.invoke(instance, new Object[0]);
            int type = mapped.getInt(instance);
            if (type < 0 || type > maxType) throw new AssertionError("type " + type + " for " + cls + "/" + der + "/" + sup);
            if (type == 0 && !(cls == 4 && der == 4)) continue;
            if (cls == 6 && (der == 2 || der == 3)) continue;
            String got = Pcm4acVehicleData.modelName(cls, 0, der, sup);
            if (!NAMES[type].equals(got)) {
                throw new AssertionError(cls + "/" + der + "/" + sup + ": stock " + CONSTANTS[type] + ", Pcm4acVehicleData " + got);
            }
            if ((got + " 1A2B").length() > Pcm4acVehicleData.NAME_MAX_CHARS) throw new AssertionError("long " + got);
            seen[type] = true;
            checked++;
        }
        StringBuffer unseen = new StringBuffer();
        for (int t = 0; t <= maxType; t++) if (!seen[t]) unseen.append(' ').append(CONSTANTS[t]);
        System.out.println("PASS: car model names match the stock CarModelAndTypeMapper (" + checked
            + " codings, types 0.." + maxType + "; never produced by the mapper:" + unseen + ")");
    }
}
