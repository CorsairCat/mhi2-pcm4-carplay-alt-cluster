package local.pcm4;

/** A21 r4: one decoded route-guidance state, as TbtMapper computes it. */
final class TbtOutput {
    boolean active;
    /** Why an inactive state releases the page (log only): route-end:..., disconnect, switch-off. */
    String reason;
    int routeState;
    String generation;
    int listed;
    int type = -1;
    int angle = Integer.MIN_VALUE;
    int[] main = new int[0];
    int[] direction = new int[0];
    int maneuverMeters = -1;
    int destinationMeters = -1;
    long remainingSeconds = -1;
    String road;
    String turnTo = "";
    int maneuverState;
    boolean lanesShown;
    int laneCount;
    short[] lanePosition = new short[0];
    short[] laneDirection = new short[0];
    byte[] laneInfo = new byte[0];
    byte[][] laneSide = new byte[0][];

    /** Numbers and enums only; strings by length. No position, names or identifiers. */
    String describe() { return describe(true); }

    /**
     * 0.8.0: the same line without the distances and the remaining time, which
     * change about once a second on a route. ClusterTbt logs a line only when
     * this shape changes (state, list, arrow, maneuver state, texts, lanes).
     */
    String shape() { return describe(false); }

    private String describe(boolean distances) {
        StringBuffer b = new StringBuffer(160);
        b.append("rs=").append(routeState).append(" list=").append(listed).append(" type=").append(type);
        b.append(" angle=").append(angle == Integer.MIN_VALUE ? "-" : String.valueOf(angle));
        b.append(" man=");
        for (int i = 0; i < main.length; i++) {
            if (i > 0) b.append(',');
            b.append(main[i]).append('/').append(direction[i]);
        }
        if (distances) {
            b.append(" dm=").append(maneuverMeters).append(" dd=").append(destinationMeters);
            b.append(" ttd=").append(remainingSeconds);
        }
        b.append(" ms=").append(maneuverState);
        b.append(" road=").append(road == null ? 0 : road.length()).append(" to=").append(turnTo.length());
        b.append(" lanes=").append(lanesShown ? laneCount : 0);
        for (int i = 0; lanesShown && i < laneCount; i++) {
            b.append(i == 0 ? ':' : ',').append(laneDirection[i] & 0xFF).append('/').append(laneInfo[i]);
        }
        return b.toString();
    }
}
