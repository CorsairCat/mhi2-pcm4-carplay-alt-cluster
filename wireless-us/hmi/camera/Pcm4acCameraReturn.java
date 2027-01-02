package local.pcm4;

/**
 * One delayed return to CarPlay after a confirmed OEM camera interruption.
 * The port observes screen ownership, schedules checks and performs the two
 * actions on its HMI dispatcher. This class has no DSI, audio or timer calls.
 */
final class Pcm4acCameraReturn {
    static final int STOP = 0, RELEASE_SCREEN = 1, REQUEST_UI = 2;
    static final int UNKNOWN = 0, MAIN_DOWN = 1, MAIN_UP = 2;
    static final int FIRST_DELAY_MS = 2800, RETRY_DELAY_MS = 450;

    private final Object device;
    private final String session;
    private final long exit;
    private String evidence;
    private long released;
    private boolean done;

    /** Create once at camera exit, with the device and session saved on entry. */
    Pcm4acCameraReturn(Object device, String session, long exit) {
        this.device = device;
        this.session = session;
        this.exit = exit;
        done = device == null || session == null || session.length() == 0 || exit < 0;
    }

    /** Invalidate queued callbacks on re-entry, deactivation or user selection. */
    synchronized void cancel() {
        done = true;
    }

    /**
     * Consume the decision before calling out. A missing or changed main-down
     * record terminates this cycle, even if the old record shows up again.
     * Pass null for missing, invalid, superseded or resumed stream evidence.
     */
    synchronized int next(long now, long sampled, Object activeDevice, String activeSession,
                          String mainDown, boolean cameraActive, boolean restricted,
                          boolean hostOwnsScreen, boolean returnPage) {
        if (done) return STOP;
        done = true;
        if (cameraActive || restricted || !hostOwnsScreen || !returnPage ||
                device != activeDevice || !session.equals(activeSession) ||
                mainDown == null || mainDown.length() == 0 ||
                sampled < exit || sampled > now || now - sampled > 250) return STOP;

        long age = now - exit;
        if (evidence == null) {
            if (age < FIRST_DELAY_MS || age > 4000) return STOP;
            evidence = mainDown;
            released = now;
            done = false;
            return RELEASE_SCREEN;
        }
        if (age > 5250 || now - released < 425 || now - released > 1250 ||
                !evidence.equals(mainDown)) return STOP;
        return REQUEST_UI;
    }

    /** Receiver record: process, generation, event time in ms, wireless, event. */
    static int mainEvent(String record, boolean wired, long entry, long exit) {
        if (record == null || record.length() >= 112 || !record.endsWith("\n") ||
                entry < 0 || exit < entry || exit - entry > 183000L) return UNKNOWN;
        long[] value = new long[5];
        int pos = 0;
        for (int i = 0; i < value.length; i++) {
            int start = pos;
            while (pos < record.length()) {
                char c = record.charAt(pos);
                if (c < '0' || c > '9') break;
                if (pos - start >= 18) return UNKNOWN;
                value[i] = value[i] * 10 + (c - '0');
                pos++;
            }
            char delimiter = i == 4 ? '\n' : ' ';
            if (pos == start || pos >= record.length() || record.charAt(pos++) != delimiter)
                return UNKNOWN;
        }
        if (pos != record.length() || value[0] == 0 || value[1] == 0 ||
                value[2] < entry - 250 || value[2] - 100 > exit ||
                value[3] != (wired ? 0 : 1)) return UNKNOWN;
        return value[4] == MAIN_DOWN ? MAIN_DOWN : value[4] == MAIN_UP ? MAIN_UP : UNKNOWN;
    }
}
