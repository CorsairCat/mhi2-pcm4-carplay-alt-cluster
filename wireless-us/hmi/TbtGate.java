package local.pcm4;

import de.audi.atip.interapp.combi.bap.audio.data.CombiBAPTMCInfoMessage;
import de.audi.atip.interapp.combi.bap.navi.CombiBAPServiceNavi;
import de.audi.atip.interapp.combi.bap.navi.data.CombiBAPDestinationInfo;
import de.audi.atip.interapp.combi.bap.navi.data.CombiBAPDestinationListEntry;
import de.audi.atip.interapp.combi.bap.navi.data.CombiBAPNaviDestination;
import de.audi.atip.interapp.combi.bap.navi.data.CombiBAPNaviLaneGuidanceData;
import de.audi.atip.interapp.combi.bap.navi.data.CombiBAPNaviManeuverDescriptor;
import de.audi.atip.interapp.combi.bap.navi.data.CombiBAPSemiDynamicRouteInfo;
import de.audi.atip.interapp.combi.bap.navi.data.EtcStatus;

/**
 * A21 r4 cluster turn-by-turn: the stock navigation BAP service as the stock
 * CombiBAPListener sees it (PatchClusterTbt wraps it in setCombiService).
 *
 * Every call passes straight through, except the route-guidance functions
 * the phone route replaces (BAP NavSD RGStatus 17, DistanceToNextManeuver 18,
 * CurrentPositionInfo 19, TurnToInfo 20, DistanceToDestination 21,
 * TimeToDestination 22, ManeuverDescriptor 23, LaneGuidance 24,
 * ManeuverState 55): while the phone owns the page those stock calls are
 * dropped, so the stock navigation cannot overwrite the iPhone route. The
 * stock values are not lost: on release ClusterTbt calls the stock
 * setCombiService again, whose updateAll() sends the stock state once more.
 * ActiveRGType (39) and every map, list and status function stay stock.
 */
final class TbtGate implements CombiBAPServiceNavi {
    final CombiBAPServiceNavi real;
    private volatile boolean owned;
    private volatile boolean rgSeen;
    int dropped;

    TbtGate(CombiBAPServiceNavi real) { this.real = real; }

    boolean owned() { return owned; }

    void own() { owned = true; }

    /** Ends ownership; stock calls pass again. Returns the RGStatus-seen marker reset for the replay. */
    void release() {
        owned = false;
        rgSeen = false;
    }

    boolean rgSeen() { return rgSeen; }

    private boolean drop() {
        if (!owned) return false;
        dropped++;
        return true;
    }

    /* ---- phone writes (ClusterTbt, on the navigation dispatcher thread) ---- */

    void phoneRGStatus(int v) { real.updateRGStatus(v); }
    void phoneDistanceToNextManeuver(int v, int u) { real.updateDistanceToNextManeuver(v, u, false, 0); }
    void phoneCurrentPosition(String s) { real.updateCurrentPositionInfo(s); }
    void phoneTurnTo(String s) { real.updateTurnToInfo(s, ""); }
    void phoneDistanceToDestination(int v, int u) { real.updateDistanceToDestination(v, u, false); }
    void phoneTimeToDestination(int type, int unit, long t) { real.updateTimeToDestination(type, unit, t); }
    void phoneManeuvers(CombiBAPNaviManeuverDescriptor[] d) { real.updateManeuverDescriptor(d); }
    void phoneLanes(boolean on, CombiBAPNaviLaneGuidanceData[] d) { real.updateLaneGuidance(on, d); }
    void phoneManeuverState(int v) { real.updateManeuverState(v); }

    /* ---- gated stock functions ---- */

    public void updateRGStatus(int a) {
        if (drop()) return;
        rgSeen = true;
        real.updateRGStatus(a);
    }
    public void updateDistanceToNextManeuver(int a, int b, boolean c, int d) {
        if (!drop()) real.updateDistanceToNextManeuver(a, b, c, d);
    }
    public void updateCurrentPositionInfo(String a) { if (!drop()) real.updateCurrentPositionInfo(a); }
    public void updateTurnToInfo(String a, String b) { if (!drop()) real.updateTurnToInfo(a, b); }
    public void updateDistanceToDestination(int a, int b, boolean c) {
        if (!drop()) real.updateDistanceToDestination(a, b, c);
    }
    public void updateTimeToDestination(int a, int b, long c) { if (!drop()) real.updateTimeToDestination(a, b, c); }
    public void updateManeuverDescriptor(CombiBAPNaviManeuverDescriptor[] a) {
        if (!drop()) real.updateManeuverDescriptor(a);
    }
    public void updateLaneGuidance(boolean a, CombiBAPNaviLaneGuidanceData[] b) {
        if (!drop()) real.updateLaneGuidance(a, b);
    }
    public void updateManeuverState(int a) { if (!drop()) real.updateManeuverState(a); }

    /* ---- pass-through ---- */

    public void showInitializingScreen() { real.showInitializingScreen(); }
    public void hideInitializingScreen() { real.hideInitializingScreen(); }
    public void updateCompassInfo(int a, int b) { real.updateCompassInfo(a, b); }
    public void updateActiveRGType(int a) { real.updateActiveRGType(a); }
    public void updateTMCInfoMessages(CombiBAPTMCInfoMessage[] a) { real.updateTMCInfoMessages(a); }
    public void updateLastDestinationsList(CombiBAPDestinationListEntry[] a) { real.updateLastDestinationsList(a); }
    public void updateFavoriteDestinationsList(CombiBAPDestinationListEntry[] a) {
        real.updateFavoriteDestinationsList(a);
    }
    public void updateHomeAddress(CombiBAPNaviDestination a) { real.updateHomeAddress(a); }
    public void routeGuidanceActDeactResult(int a) { real.routeGuidanceActDeactResult(a); }
    public void repeatLastNavAnnouncementResult(int a) { real.repeatLastNavAnnouncementResult(a); }
    public void updateVoiceGuidanceState(int a) { real.updateVoiceGuidanceState(a); }
    public void updateInfoStates(int a) { real.updateInfoStates(a); }
    public void updateTrafficBlockIndication(int a) { real.updateTrafficBlockIndication(a); }
    public void updateMapColor(int a) { real.updateMapColor(a); }
    public void updateMapType(int a, int b) { real.updateMapType(a, b); }
    public void updateSupportedMapTypes(boolean a, int b) { real.updateSupportedMapTypes(a, b); }
    public void updateMapView(int a, int b) { real.updateMapView(a, b); }
    public void updateSupportedMapViews(int a, int b) { real.updateSupportedMapViews(a, b); }
    public void updateMapVisibility(boolean a, boolean b) { real.updateMapVisibility(a, b); }
    public void updateMapOrientation(int a) { real.updateMapOrientation(a); }
    public void updateMapScale(int a, boolean b, int c, int d, boolean e) { real.updateMapScale(a, b, c, d, e); }
    public void updateDestinationInfo(CombiBAPDestinationInfo a) { real.updateDestinationInfo(a); }
    public void updateAltitude(int a, int b) { real.updateAltitude(a, b); }
    public void updateOnlineNavigationState(int a, int b, int c) { real.updateOnlineNavigationState(a, b, c); }
    public void updateExitView(int a, int b) { real.updateExitView(a, b); }
    public void updateSemidynamicRouteGuidance(CombiBAPSemiDynamicRouteInfo a) {
        real.updateSemidynamicRouteGuidance(a);
    }
    public void poiSearchResult(int a, int b) { real.poiSearchResult(a, b); }
    public void updatePOIListSize(int a) { real.updatePOIListSize(a); }
    public void updateFSGSetup(int a, boolean b) { real.updateFSGSetup(a, b); }
    public void updateMapPresentation(boolean a, boolean b, boolean c) { real.updateMapPresentation(a, b, c); }
    public void updateEtcStatus(EtcStatus a) { real.updateEtcStatus(a); }
}
