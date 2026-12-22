import java.lang.reflect.Field;
import java.util.LinkedHashMap;
import java.util.Map;

/**
 * US K5186_1 / MU1476 driver for PatchSmi: the same hooks, the same helper
 * classes and the same output layout, pinned to the US stock classes.
 *
 * Of the 17 classes PatchSmi hooks, 11 are byte-identical in the US and CN
 * JXE conversions. The other 6 differ only in code that no hook touches (the
 * US terminalmode passes an IDSISmartphoneManager$ISmartphoneProperties into
 * TMDeviceControl, BTDSIController, StartService and StopService, and the
 * synthetic access$NNNN accessors are renumbered by one). Every hooked method
 * is bytecode-equivalent once each accessor is compared by what it does; see
 * wireless-us/hmi/us/MethodCmp.java. PatchSmi's own checks (accessor
 * chain, one activation timeout, one deactivateDevice per listener, ASM
 * verification) run unchanged on the US classes.
 *
 * The CN pin of each replaced class is checked first, so a change to
 * PatchSmi's table stops this build instead of being overwritten.
 *
 * Usage: PatchUsSmi us-stock.jar input-addon.jar probe-classes-dir output.jar
 */
public final class PatchUsSmi {
    private static final String TM = "de/audi/app/terminalmode/";
    private static final String STATE = TM + "device/TMDeviceControl$SM$BaseState$";

    /** class, CN pin (as in PatchSmi), US pin (US JXE 1eccb000…, stock.jar f85ce460…). */
    static final String[][] US_PINS = {
        { TM + "device/TMDeviceControl",
          "86c4f9e4fa425690f6463f2ea9d73f528cbdc3c09402a22341270910ba90b310",
          "1138e42093792bd12b1a78ec096bb58bcc6a1ac35a2ae30d4a9c7b5797498c39" },
        { STATE + "DiscoveredState$Busy",
          "e9fc822258d2ad5e9d10bad861ffb79a7b71c0dc3d67322aa5e966456c8e024f",
          "7f994c83e783e78463e1c9dad26a818659d30edfc4b350009184f80a57c442ec" },
        { STATE + "DiscoveredState$Busy$SubsystemActive$ActivatingSubsystem",
          "9d35beeae2d80cf4f93418bf1e87849a22f4f50a9abdd57a006f9d5348fe057f",
          "a98047e571ed00efc8103dcea37a1a998f9b35aa182f6579c62d1cd92109ba25" },
        { TM + "smartphone/carplay/CarPlayDSIManager",
          "c6180e6dcf91b1a8b8e0f548b5ae8988b0cc81be2863f5da228825c4290a9490",
          "faff9519e66c19adeadfe623b2ff7700cb7b8ea6c492c31799a2113eedb8de59" },
        { TM + "SmartphoneManager",
          "736cf50b2886968a757c6a6008d3312bd8797d88ae083f8f4eb9d80b5af960cb",
          "d2f6ab2475bc350659316e98a8487c5a174ef2338de63791364b7657d36d7390" },
        { TM + "bt/dsi/BTDSIController",
          "686bc1d87e7af224d2a85f0644a9630251bc73b89af318c6c78f31e6eaa9605a",
          "ce301d629a64cd13fc9dd8891e84278869aec6a05d795bad6b385e9fb175a29f" },
    };

    /** The 11 classes whose US stock bytes equal CN (pins used as they are;
     *  0.6.12 added CurrentPlayingTrackHandler and TerminalModeBapCombi$AudioStateListener;
     *  0.6.16 added sdsmanager SDSHMIListener, cd8d70f1 in both). */
    static final int SAME_AS_CN = 11;

    @SuppressWarnings("unchecked")
    public static void main(String[] args) throws Exception {
        if (args.length != 4) throw new IllegalArgumentException("usage: PatchUsSmi STOCK IN CLASSES OUT");
        Field field = PatchSmi.class.getDeclaredField("STOCK");
        field.setAccessible(true);
        Map<String, String> stock = (Map<String, String>) field.get(null);
        if (!(stock instanceof LinkedHashMap) || stock.size() != US_PINS.length + SAME_AS_CN) {
            throw new IllegalStateException("PatchSmi pin table changed: " + stock.size() + " classes");
        }
        for (String[] pin : US_PINS) {
            if (!pin[1].equals(stock.get(pin[0]))) {
                throw new IllegalStateException("PatchSmi CN pin changed for " + pin[0] + ": " + stock.get(pin[0]));
            }
            stock.put(pin[0], pin[2]); // same key: hook order is kept
        }
        System.out.println("US pins: " + US_PINS.length + " replaced, " + SAME_AS_CN + " shared with CN");
        PatchSmi.main(args);
    }
}
