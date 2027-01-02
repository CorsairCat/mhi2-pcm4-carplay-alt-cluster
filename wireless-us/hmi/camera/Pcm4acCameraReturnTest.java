package local.pcm4;

/** Synthetic clock and receiver events. No vendor classes or sleeps. */
public final class Pcm4acCameraReturnTest {
    private static final Object PHONE = new Object();
    private static final long ENTRY = 10000, EXIT = 33000;
    private static int checks;

    private static void check(boolean ok, String scenario) {
        checks++;
        if (!ok) throw new AssertionError(scenario);
    }

    private static int dispatch(Pcm4acCameraReturn cycle, boolean usb, long age,
                                String record, String change) {
        long now = EXIT + age;
        String session = usb ? "USB0" : "wireless-session";
        int signal = Pcm4acCameraReturn.mainEvent(record, usb, ENTRY, EXIT);
        if ("cancel".equals(change)) cycle.cancel();
        return cycle.next(now, now - ("stale".equals(change) ? 251 : 0),
                "device".equals(change) ? new Object() : PHONE,
                "session".equals(change) ? "other" : session,
                signal == Pcm4acCameraReturn.MAIN_DOWN ? record : null,
                "camera".equals(change), "restricted".equals(change),
                !"phone owns screen".equals(change), !"MEDIA".equals(change));
    }

    private static void replay(boolean usb) {
        String session = usb ? "USB0" : "wireless-session";
        String suffix = usb ? " 0 1\n" : " 1 1\n";
        String down = "23 2 10010" + suffix;
        String setup = usb ? "23 2 32000 0 2\n" : "23 2 32000 1 2\n";
        String changed = "23 3 10010" + suffix;
        int stop = Pcm4acCameraReturn.STOP, release = Pcm4acCameraReturn.RELEASE_SCREEN;
        Pcm4acCameraReturn cycle = new Pcm4acCameraReturn(PHONE, session, EXIT);
        check(dispatch(cycle, usb, 2800, down, "") == release, "sustained loss");
        check(dispatch(cycle, usb, 3250, down, "") == Pcm4acCameraReturn.REQUEST_UI, "UI retry");
        check(dispatch(cycle, usb, 3700, down, "") == stop, "no second retry");

        String[] changes = { "camera", "restricted", "phone owns screen", "MEDIA", "device",
                             "session", "stale", "cancel", "SETUP", "missing" };
        for (int i = 0; i < changes.length; i++) {
            String choice = changes[i];
            String event = choice.equals("SETUP") ? setup : choice.equals("missing") ? null : down;
            for (int stage = 0; stage <= 1; stage++) {
                cycle = new Pcm4acCameraReturn(PHONE, session, EXIT);
                if (stage == 1) check(dispatch(cycle, usb, 2800, down, "") == release, "first");
                check(dispatch(cycle, usb, 2800 + stage * 450, event, choice) == stop, choice);
                check(dispatch(cycle, usb, 3700, down, "") == stop, "stale callback " + choice);
            }
        }
        cycle = new Pcm4acCameraReturn(PHONE, session, EXIT);
        check(dispatch(cycle, usb, 2800, down, "") == release, "first generation");
        check(dispatch(cycle, usb, 3250, changed, "") == stop, "receiver changed");
        check(Pcm4acCameraReturn.mainEvent(down, !usb, ENTRY, EXIT) == 0, "other transport");
        check(Pcm4acCameraReturn.mainEvent(setup, usb, ENTRY, EXIT) == 2, "setup");
        String[] bad = { "", down.trim(), down + "\n", "23 2 0" + suffix, "23 2 33101" + suffix,
                         "23 0 10010" + suffix, "x 2 10010" + suffix, "23 2 10010 1 1 2\n",
                         "1234567890123456789 2 10010" + suffix };
        for (int i = 0; i < bad.length; i++)
            check(Pcm4acCameraReturn.mainEvent(bad[i], usb, ENTRY, EXIT) == 0, "invalid " + i);

        int[] first = {2799, 4001};
        for (int i = 0; i < first.length; i++) {
            cycle = new Pcm4acCameraReturn(PHONE, session, EXIT);
            check(dispatch(cycle, usb, first[i], down, "") == stop, "first window");
        }
        int[] gap = {424, 425, 1250, 1251};
        for (int i = 0; i < gap.length; i++) {
            cycle = new Pcm4acCameraReturn(PHONE, session, EXIT);
            check(dispatch(cycle, usb, 4000, down, "") == release, "latest release");
            int expected = i == 1 || i == 2 ? Pcm4acCameraReturn.REQUEST_UI : stop;
            check(dispatch(cycle, usb, 4000 + gap[i], down, "") == expected, "retry window");
        }
    }

    public static void main(String[] args) {
        replay(false);
        replay(true);
        System.out.println("PASS camera return, wireless and USB, " + checks + " checks");
    }
}
