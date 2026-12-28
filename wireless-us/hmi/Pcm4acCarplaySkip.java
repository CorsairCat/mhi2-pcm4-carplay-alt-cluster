package local.pcm4;

import java.lang.reflect.Field;
import java.lang.reflect.Method;
import java.util.Hashtable;

import de.audi.app.terminalmode.IContext;
import de.audi.atip.interapp.combi.bap.audio.CombiBAPServiceTerminalModeListener;

/**
 * 0.7.17: cluster skip (next / previous) into CarPlay for the CN-family HMI
 * (MU0815, MU0816, MU0818).
 *
 * The cluster's audio module sends a skip to whichever
 * CombiBAPServiceTerminalModeListener is registered (ServiceManagerAudio wires
 * it to the TerminalMode connector). The MU1101 and later HMI registers one from
 * TerminalModeBapCombi.init(); the CN-family HMI has the same cluster code but
 * registers none, so a skip from the cluster never reaches the phone. PatchSkip
 * calls register() at the end of the stock TerminalModeBapCombi.init(); this
 * listener then does what the later firmware does: skip on the phone's player,
 * then confirm the skip to the cluster.
 *
 * 0.7.21: on these HMIs the cluster audio module's service tracker did not
 * watch for this listener, so register() alone never connected it (no skip
 * reached the phone on a MU0815 car); PatchSkipTrack adds it via track().
 *
 * Everything is guarded: a failure only means no skip, never a stopped HMI.
 */
public final class Pcm4acCarplaySkip implements CombiBAPServiceTerminalModeListener {
    private static boolean registered;
    private static Field bapService;

    private final IContext context;
    private final Object owner;

    private Pcm4acCarplaySkip(IContext context, Object owner) {
        this.context = context;
        this.owner = owner;
    }

    /** End of the stock TerminalModeBapCombi.init() (PatchSkip). */
    public static synchronized void register(IContext context, Object owner) {
        try {
            if (registered || context == null) return;
            context.getServiceManager().registerService(CombiBAPServiceTerminalModeListener.class,
                    new Pcm4acCarplaySkip(context, owner), new Hashtable(0));
            registered = true;
            Pcm4acSmiProbe.carplaySkip("registered");
        } catch (Throwable error) {
            Pcm4acSmiProbe.carplaySkip("register-error=" + error.getClass().getName());
        }
    }

    /**
     * Cluster skip tracker (PatchSkipTrack). The CN-family ServiceManagerAudio
     * tracks the Tuner, Media, TV and Tone listeners but not the TerminalMode
     * one (MU1476 tracks all five), so the listener registered above never
     * reached the cluster's TerminalMode connector and no skip arrived. The
     * patched trackServices() passes its name list through here before it
     * opens its tracker; the stock addingService already hands a
     * TerminalMode listener to the connector. Any failure returns the stock list.
     */
    public static String[] track(String[] names) {
        try {
            if (names == null) return names;
            for (int i = 0; i < names.length; i++) {
                if (TRACKED.equals(names[i])) {
                    Pcm4acSmiProbe.carplaySkip("tracker already n=" + names.length);
                    return names;
                }
            }
            String[] out = new String[names.length + 1];
            System.arraycopy(names, 0, out, 0, names.length);
            out[names.length] = TRACKED;
            Pcm4acSmiProbe.carplaySkip("tracker n=" + names.length + "->" + out.length);
            return out;
        } catch (Throwable error) {
            return names;
        }
    }

    private static final String TRACKED = "de.audi.atip.interapp.combi.bap.audio.CombiBAPServiceTerminalModeListener";

    /** Cluster skip: count > 0 next, count < 0 previous. */
    public void skip(int count) {
        boolean sent = false;
        try {
            context.getSmartphoneDSIManager().getPlayerModificationListener().skip(count > 0, Math.abs(count));
            sent = true;
        } catch (Throwable ignored) {
            // No skip; the cluster still gets an answer below.
        }
        boolean confirmed = confirm(sent);
        Pcm4acSmiProbe.carplaySkip("count=" + count + " sent=" + sent + " confirmed=" + confirmed);
    }

    /** The later firmware's TerminalModeBapCombi.skipResult: the cluster's connector answers the skip. */
    private boolean confirm(boolean result) {
        try {
            Object service;
            synchronized (Pcm4acCarplaySkip.class) {
                if (bapService == null) {
                    Field field = owner.getClass().getDeclaredField("bapService");
                    field.setAccessible(true);
                    bapService = field;
                }
                service = bapService.get(owner);
            }
            if (service == null) return false;
            Method method = service.getClass().getMethod("skipResult", new Class[] { Boolean.TYPE });
            method.invoke(service, new Object[] { result ? Boolean.TRUE : Boolean.FALSE });
            return true;
        } catch (Throwable ignored) {
            return false;   // e.g. the cluster connector is not up yet (NullCombiBAPService)
        }
    }

    public void switchSource(int sourceType, int slot, int partition) {
    }

    public void setActiveSourceState(int state, int scope) {
    }

    public void selectListEntry(int handle) {
    }

    public void selectListEntryPresetList(int handle) {
    }

    public void startSeek(int direction) {
    }

    public void cancelSeek() {
    }

    public void setPreferredList(int list) {
    }

    public void getNextListPos(int handle, int count) {
    }

    public void activateSource(int sourceType) {
    }
}
