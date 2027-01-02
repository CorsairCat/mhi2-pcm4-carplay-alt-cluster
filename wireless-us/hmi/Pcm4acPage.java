package local.pcm4;

import java.io.*;
import java.util.ArrayList;
import java.util.Locale;
import de.audi.atip.i18n.ILanguageManager;
import de.audi.atip.i18n.Language;
import de.audi.atip.start.ILastmodeHandler;
import com.elektrobit.hmi.widgets.core.*;
import com.elektrobit.hmi.widgets.core.renderer.*;
import de.audi.atip.hmi.view.Screen;
import de.audi.atip.hmi.event.GestureEvent;
import de.audi.atip.hmi.event.KeyEvent;
import de.audi.atip.hmi.event.RunnableEvent;
import de.audi.tghu.system.hmi.porschehigh.FontFactory;

/**
 * A local subpage in the stock CAR screen. No global event/model IDs.
 *
 * Wireless 0.6.0 layout (B1): the stock CAR settings pattern, decoded from
 * lsd.jxe (carSettingsCarLocking): the list takes the stock list's place
 * (x=319, 481 wide, 3 items a page) next to the stock car picture, which stays
 * visible and follows the car model as on every stock CAR page. Each item is
 * Button > VGroup > [HGroup: label (font 1) + stock tick, MultiLine: two lines
 * (font 7, CAR colour 2)]. The cluster view opens a choice popup built from
 * the stock options popup geometry and bitmaps; the save status sits in the
 * title bar.
 *
 * 0.6.2: while the page is open the car picture is the stock System settings
 * cockpit (Cockpit), with a dark fade under the list and, in the cluster's
 * right dial, our own small preview of the current Cluster view. Every part
 * falls back to the 0.6.1 look (the stock car picture) when it cannot be built.
 *
 * 0.6.9: Cluster display (Standard / Cayenne 958), a choice popup like Cluster
 * view, saved through Pcm4acSettings (own database key) and applied at the
 * next CarPlay connection; row subtitles applied once the rows are connected.
 *
 * 0.6.10: row subtitles are two plain Labels (as the row headings, which never
 * went blank) instead of a MultiLine: MultiLine.setText rebuilds and detaches
 * its line Labels and hides them by absolute position at paint time, and
 * 0.6.9 still showed empty subtitles on some first entries.
 * 0.6.11: the same for the CarPlay settings entry in the stock CAR list, and
 * the subtitle height follows its line count as the stock MultiLine did (no
 * empty line under a one-line subtitle).
 *
 * 0.6.16: "Connect Wireless CarPlay" first in the list opens the pairing
 * window (Pcm4acPairWindow: Bluetooth visible for 3 minutes, ended by a new bond,
 * a CarPlay session, the timeout or a second tap); its subtitle shows the
 * window's state. The "Back to vehicle settings" item is gone: the Back key
 * closes the page as before.
 *
 * 0.7.7: a last "Version" row shows the installed package from the install
 * record (/mnt/persist/pcm4-carplay/installed, written by carplay.sh):
 * "v<version> · Wired" for the wired package, "· Wireless" for a wireless
 * trial or full install. Read once per page open; selecting it does nothing.
 *
 * 0.7.9: "Wireless start wait" (after Motion data): how long the iPhone must
 * be on the car Wi-Fi before wireless CarPlay starts: 15 s, 10 s, 5 s or 1 s
 * (0.8.5-rc2: 1 s is the default, was 15 s), chosen in a popup like Cluster view. Sent as wait=N with the switches
 * (Flags); the keeper writes wifi-settle.conf and the daemon uses it at the
 * next start. Unavailable with the wired package.
 *
 * 0.7.18: "Navigation start wait" (after Wireless start wait): how long the
 * stock HMI start-up waits for navigation (stock WAIT_FOR_MAP_AVAILABLE, 20 s)
 * before it starts the rest (phone, car data, CarPlay): 20 s (default), 10 s,
 * 5 s or 3 s. Sent as navwait=N with the switches; the keeper writes
 * nav-wait.conf and lsd.sh passes it to the HMI at the next start. Navigation
 * itself still loads; only the start-up stops waiting for it.
 *
 * 0.8.4: "Wi-Fi video bundling" (after Motion data), a switch, off by default:
 * A-MPDU for the video access category on the car hotspot (the 0.8.0-0.8.4-rc2
 * table, suspected of the lower frame rate over Wi-Fi). Sent as aggr=0|1 with
 * the switches; the keeper creates or removes wifi-video-aggr.enabled and
 * start-ap.sh reads it at the next hotspot start (the firmware takes the
 * table only before a phone joins). Unavailable with the wired package.
 *
 * 0.8.5: "CarPlay before navigation" (after Navigation start wait), a switch,
 * off by default: the stock HMI start-up starts its CarPlay app right after
 * Search, before navigation, instead of 22nd in its list. Sent as early=0|1
 * with the switches; the keeper creates or removes startup-before-navi.enabled
 * and lsd.sh points the HMI at the profile's reordered start-up list at the
 * next PCM start. Unavailable with the wired package (no list there).
 *
 * "Buffered music" (after CarPlay before navigation), a switch, off by default:
 * the receiver offers the phone's buffered media stream. 0.8.6: on a BOSE or
 * Burmester surround amplifier (/tmp/pcm4-amplifier 19 or 23, from the
 * vehicle-data add-on) the row reads "Buffered music (5.1 Atmos)" and the
 * receiver outputs 5.1; otherwise buffered music is stereo. Sent as spatial=0|1 with the switches; the
 * keeper creates or removes spatial-audio.enabled and the receiver reads it
 * at the next CarPlay session. Offered only where the keeper reports
 * spatialok=1 (a firmware the package enables it for); unavailable with the
 * wired package.
 */
public final class Pcm4acPage {
    /** 0.8.6: the amplifier type the vehicle-data add-on wrote (DSISound). */
    static String amplifierPath="/tmp/pcm4-amplifier";
    /** True for the two Porsche surround amplifiers: 19 BOSE, 23 Burmester. */
    static boolean surroundAmplifier() {
        String text;
        try {text=Pcm4acSettings.read(amplifierPath,16);}catch(IOException absent){return false;}
        if(text==null)return false;
        text=text.trim();
        return text.equals("19")||text.equals("23");
    }
    private static final String MARKER="pcm4ac-page-panel",STATUS="pcm4ac-page-status",POPUP="pcm4ac-page-popup",PROFILES="pcm4ac-page-profiles",WAIT_POPUP="pcm4ac-page-waits",NAV_WAIT_POPUP="pcm4ac-page-navwaits";
    /* Item ids (rows[] index): 0-3 cluster controls, 4 cluster display
     * profile, 5-11 the wireless and cluster switches in Flags.KEYS order
     * (10 Wi-Fi video bundling, 0.8.4; 11 CarPlay before navigation, 0.8.5;
     * 12 Buffered music), 13 Connect Wireless CarPlay, 14 Version, 15 Wireless
     * start wait, 16 Navigation start wait. ORDER is the list order:
     * connect | cluster map, cluster view, cluster display, turn-by-turn | speed
     * limit, ETA, map zoom | vehicle data, app channel, motion, video bundling,
     * start wait, navigation wait, CarPlay before navigation, spatial audio | version. */
    static final int CLUSTER=0,MODE=1,SPEED=2,ETA=3,PROFILE=4,FLAG_ROW=5,AGGR=FLAG_ROW+5,EARLY=FLAG_ROW+6,SPATIAL=FLAG_ROW+7,PAIR=13,VERSION=14,WAIT=15,NAV_WAIT=16,ROWS=17;
    static final int[] ORDER={PAIR,CLUSTER,MODE,PROFILE,FLAG_ROW+4,SPEED,ETA,FLAG_ROW+3,FLAG_ROW,FLAG_ROW+1,FLAG_ROW+2,AGGR,WAIT,NAV_WAIT,EARLY,SPATIAL,VERSION};
    static final String INSTALL_RECORD="/mnt/persist/pcm4-carplay/installed";
    /** The install record's version and package, or null when absent or unreadable. */
    static String[] installed(String path) {
        String text;
        try {text=Pcm4acSettings.read(path,512);}catch(Throwable absent){return null;}
        String version=null,pack=null;int at=0;
        while(at<text.length()) {
            int end=text.indexOf('\n',at);if(end<0)end=text.length();
            String line=text.substring(at,end).trim();at=end+1;
            if(line.startsWith("version="))version=line.substring(8);
            else if(line.startsWith("package="))pack=line.substring(8);
        }
        if(version==null || version.length()==0 || version.length()>16 || pack==null)return null;
        // MAJOR.MINOR.PATCH with an optional -rcN (0.8.0-rc1).
        int rc=version.indexOf("-rc");
        String release=rc<0?version:version.substring(0,rc);
        if(release.length()==0 || (rc>=0 && version.length()==rc+3))return null;
        for(int i=0;i<release.length();i++){char c=release.charAt(i);if(!(c=='.' || (c>='0' && c<='9')))return null;}
        for(int i=rc<0?version.length():rc+3;i<version.length();i++){char c=version.charAt(i);if(!(c>='0' && c<='9'))return null;}
        return new String[]{version,pack};
    }
    /* CAR colorArrays[2] (normal, disabled, focused): the stock info text colour. */
    static final int[] INFO_COLORS={-2430480,-12170416,-2430480};
    private Pcm4acPage() { }
    private static String mode() {
        try {return Pcm4acSettings.read("/mnt/app/root/pcm4-projection/page-enabled",16);}
        catch(IOException missing){return "";}
    }
    /* 0.8.0-rc3: the last HEALTH_KEEP lines, numbered, oldest first (one
     * line could not say what the page did before its last close). */
    static final int HEALTH_KEEP=8;
    private static final String[] healthLines=new String[HEALTH_KEEP];
    private static void health(String value) {
        healthWrites++;
        healthLines[(healthWrites-1)%HEALTH_KEEP]="#"+healthWrites+" "+value;
        StringBuffer text=new StringBuffer("PCM4PAGE1\n");
        for(int i=Math.max(0,healthWrites-HEALTH_KEEP);i<healthWrites;i++)text.append(healthLines[i%HEALTH_KEEP]).append('\n');
        try {Pcm4acSettings.write("/tmp/pcm4ac-page-health",text.append("END1\n").toString());}
        catch(IOException ignored) { }
    }
    static final int LASTMODE_TERMINAL=-1,LASTMODE_CAR=7,LASTMODE_HOME=40;
    /**
     * 0.6.6: our page must not leave CAR (HMI app 7) as the persisted last mode
     * (field: black boots in a row after a shutdown on this page). Called once per
     * page open, never on a constructor path. Stock LastmodeHandler.setLastmode(-1,
     * app, true) is the call stock makes when an app is reached: StartupState.setLastmode
     * stores the app, sets the initial-application model value and, for a valid
     * non-transient app, writes the persisted last mode; it starts no app and changes
     * no screen. Only an audio app would also move audio focus, so Home (40) must not
     * be an audio last mode; the fallback is the current audio source, which already
     * has the focus. Identical classes on CN, US, P1502 and ER (javap compared).
     */
    static String lastmodeGuard() {
        try {
            de.audi.atip.base.IFrameworkAccess f=Widget.framework;
            ILastmodeHandler h=f==null?null:f.getLastmodeHandler();
            if(h==null)return "LASTMODE keep: no handler";
            int now=h.getLastmode(LASTMODE_TERMINAL);
            if(now!=LASTMODE_CAR)return "LASTMODE keep "+now;
            int target=-1;
            if(h.isValidLastmode(LASTMODE_HOME) && !h.isValidAudioLastmode(LASTMODE_HOME))target=LASTMODE_HOME;
            else {
                int audio=h.getLastmodeAudio(LASTMODE_TERMINAL);
                if(audio!=LASTMODE_CAR && h.isValidLastmode(audio))target=audio;
            }
            if(target<0)return "LASTMODE keep 7: no home or audio last mode";
            h.setLastmode(LASTMODE_TERMINAL,target,true);
            int after=h.getLastmode(LASTMODE_TERMINAL);
            return after==target?"LASTMODE 7->"+target:"LASTMODE ERROR 7->"+target+" left "+after;
        }catch(Throwable failure){return "LASTMODE ERROR "+where(failure);}
    }
    static Widget find(Widget root,String name) {
        ArrayList pending=new ArrayList();pending.add(root);int visited=0;
        while(!pending.isEmpty() && visited++<512) {
            Widget w=(Widget)pending.remove(pending.size()-1);
            if(name.equals(w.getWidgetName()))return w;
            ArrayList children=w.getChildren();
            if(children!=null)for(int i=0;i<children.size() && pending.size()<512;i++)pending.add(children.get(i));
        }
        return null;
    }
    private static int healthWrites;
    public static Screen decorate(Screen original) {
        String mode="";
        try {
            mode=mode();
            int before=healthWrites;
            Screen result=decorate(original,mode);
            // 0.6.3: say why the entry is missing when nothing else did.
            if(healthWrites==before) {
                if(!"test\n".equals(mode) && !"add\n".equals(mode))
                    health("OFF page flag "+(mode.length()==0?"missing":"unexpected"));
                else if(original instanceof ScreenWidget && find((ScreenWidget)original,MARKER)==null)
                    health("SKIP CAR screen already initialised; entry not attached");
            }
            return result;
        }
        catch(Throwable failure){health("ERROR "+where(failure));return original;}
    }
    /** Class of a failure and its top stack frame (class.method:line), for the health line. */
    static String where(Throwable failure) {
        String text=failure.getClass().getName();
        try {
            StackTraceElement[] frames=failure.getStackTrace();
            if(frames!=null && frames.length>0) {
                StackTraceElement top=frames[0];
                text+=" at "+top.getClassName()+"."+top.getMethodName()+":"+top.getLineNumber();
            }
        }catch(Throwable unavailable) { }
        return text;
    }
    static Screen decorate(Screen original,String mode) throws Throwable {
        if(!"test\n".equals(mode) && !"add\n".equals(mode))return original;
        if(!(original instanceof ScreenWidget)) {health("ERROR unsupported screen type");return original;}
        ScreenWidget root=(ScreenWidget)original;
        java.lang.reflect.Field initialized=Widget.class.getDeclaredField("inited");
        initialized.setAccessible(true);
        if(initialized.getBoolean(root) || find(root,MARKER)!=null)return original;
        Widget candidate=find(root,"listMenu");
        if(!(candidate instanceof ListMenu) || candidate.getParent()==null){health("ERROR stock list absent");return original;}
        ListMenu stock=(ListMenu)candidate;
        Widget bar=find(root,"titleBar");
        Panel panel=new Panel(stock,find(root,"screenTitleLabel"));
        Entry entry=new Entry(panel);
        if("test\n".equals(mode)) {
            health("PASS construction-only; stock tree unchanged; no DB writes");return original;
        }
        Widget parent=stock.getParent(),statusParent=bar!=null?bar:root,car=find(root,"carImage");
        try {parent.add(panel);statusParent.add(panel.status);root.add(panel.popup);root.add(panel.profiles);root.add(panel.waits);root.add(panel.navWaits);stock.add(entry);}
        catch(Throwable failure) {
            try {if(entry.getParent()!=null)stock.remove(entry);}catch(Throwable ignored){}
            try {if(panel.navWaits.getParent()!=null)root.remove(panel.navWaits);}catch(Throwable ignored){}
            try {if(panel.waits.getParent()!=null)root.remove(panel.waits);}catch(Throwable ignored){}
            try {if(panel.profiles.getParent()!=null)root.remove(panel.profiles);}catch(Throwable ignored){}
            try {if(panel.popup.getParent()!=null)root.remove(panel.popup);}catch(Throwable ignored){}
            try {if(panel.status.getParent()!=null)statusParent.remove(panel.status);}catch(Throwable ignored){}
            try {if(panel.getParent()!=null)parent.remove(panel);}catch(Throwable ignored){}
            throw failure;
        }
        // Optional: the page works without it (the stock car picture stays).
        panel.cockpit=Cockpit.attach(car);
        health("PASS CarPlay entry attached; entry-subtitle="+entry.subtitleFlag()+(bar==null?"; no titleBar, status on screen":"")+"; "+Cockpit.note);return original;
    }
    /* 0.7.15: input counter for the call-at-start freeze: every key press and
     * every screen leave of the HMI passes the two ScreenWidget hooks below.
     * /tmp/pcm4ac-hmi-input (counts, key code, ms since the first event; no
     * text) is rewritten for the first 20 events, then at most twice a second,
     * so a frozen screen shows whether keys still reach the HMI. */
    private static int keys,leaves,lastKey;
    private static long firstEvent,lastKeyAt,lastLeaveAt,lastWrite;
    static String inputLine(){return "PCM4INPUT1\nkeys="+keys+" leaves="+leaves+" last_key="+lastKey+" last_key_ms="+lastKeyAt+" last_leave_ms="+lastLeaveAt+"\nEND1\n";}
    static void input(boolean key,int code) {
        try {
            long now=System.currentTimeMillis();String line;
            synchronized(Pcm4acPage.class) {
                if(firstEvent==0)firstEvent=now;
                if(key){keys++;lastKey=code;lastKeyAt=now-firstEvent;}else{leaves++;lastLeaveAt=now-firstEvent;}
                if(keys+leaves>20 && now-lastWrite<500)return;
                lastWrite=now;line=inputLine();
            }
            Pcm4acSettings.write("/tmp/pcm4ac-hmi-input",line);
        }catch(Throwable ignored){}
    }
    public static boolean back(ScreenWidget root,KeyEvent event,boolean release) {
        try {
            if(!release)input(true,event.getKeyCode());
            if(event.isConsumed())return false;
            int code=event.getKeyCode();if(code!=15 && code!=41)return false;
            Widget found=find(root,MARKER);
            if(!(found instanceof Panel) || !((Panel)found).open)return false;
            Panel panel=(Panel)found;
            // Back closes an open choice popup first, then the page.
            if(release){Popup shown=panel.shownPopup();if(shown!=null)shown.close(true);else panel.close(true);}
            event.consume();return true;
        }catch(Throwable failure){health("ERROR back "+where(failure));return false;}
    }
    public static void leaving(ScreenWidget root) {
        input(false,0);
        try {Widget found=find(root,MARKER);if(found instanceof Panel)((Panel)found).close(false);}
        catch(Throwable failure){health("ERROR leave "+where(failure));}
    }
    private static Locale displayLocale() {
        try {
            ILanguageManager manager=Widget.framework==null?null:Widget.framework.getLanguageMgr();
            Language language=manager==null?null:manager.getCurrentLanguage("LANG_COMPONENT_HMI");
            Locale locale=language==null?null:language.getLocale();
            if(locale!=null)return locale;
        }catch(RuntimeException unavailable) { }
        return Locale.getDefault();
    }

    /** Page strings: en, de, fr, it, es, zh-CN, zh-TW, ja, ru (en for any other PCM language). */
    static final class Text {
        static final String[][] S={
            {"CarPlay settings","CarPlay-Einstellungen","Réglages CarPlay","Impostazioni CarPlay","Ajustes de CarPlay","CarPlay 设置","CarPlay 設定","CarPlay 設定","Настройки CarPlay"},
            {"Cluster map","Kombi-Karte","Carte au combiné","Mappa nel quadro","Mapa en el cuadro","仪表盘地图","儀錶板地圖","メーター地図","Карта на панели"},
            {"Show the map in the cluster","Karte im Kombi anzeigen","Afficher la carte au combiné","Mostra la mappa nel quadro","Mostrar el mapa en el cuadro","在仪表盘显示地图","在儀錶板顯示地圖","メーターに地図を表示","Показать карту на панели"},
            {"Cluster view","Anzeige im Kombi","Affichage au combiné","Vista nel quadro","Vista en el cuadro","仪表盘视图","儀錶板視圖","メーター表示","Вид на панели"},
            {"Map only","Nur Karte","Carte seule","Solo mappa","Solo mapa","仅地图","僅地圖","地図のみ","Только карта"},
            {"Instructions only","Nur Navigationshinweise","Guidage seul","Solo indicazioni","Solo indicaciones","仅导航提示","僅導航提示","案内のみ","Только подсказки"},
            {"Map + instructions","Karte und Navigationshinweise","Carte et guidage","Mappa e indicazioni","Mapa e indicaciones","地图和导航提示","地圖和導航提示","地図と案内","Карта и подсказки"},
            {"Speed limit","Tempolimit","Limitation de vitesse","Limite di velocità","Límite de velocidad","限速提示","限速提示","制限速度","Ограничение скорости"},
            {"Show CarPlay speed limit","CarPlay-Tempolimit anzeigen","Afficher la limite CarPlay","Mostra il limite CarPlay","Mostrar el límite de CarPlay","显示 CarPlay 限速","顯示 CarPlay 限速","CarPlay の制限速度を表示","Показывать ограничение скорости"},
            {"Arrival time","Ankunftszeit","Heure d’arrivée","Orario di arrivo","Hora de llegada","到达时间","抵達時間","到着時刻","Время прибытия"},
            {"Arrival time and distance left","Ankunftszeit und Restentfernung","Heure d’arrivée et distance","Orario e distanza residua","Hora de llegada y distancia","到达时间和剩余距离","抵達時間和剩餘距離","到着時刻と残り距離","Время прибытия и остаток пути"},
            {"Follows the phone","Wie am Telefon","Selon le téléphone","Come sul telefono","Según el teléfono","跟随手机","依手機設定","iPhone に従う","Как на телефоне"},
            {"Unavailable","Nicht verfügbar","Indisponible","Non disponibile","No disponible","不可用","無法使用","利用不可","Недоступно"},
            {"Settings not loaded - tap to load","Nicht geladen – tippen","Non chargés – toucher","Non caricate – tocca","Sin cargar: toca para cargar","尚未加载设置，点按加载","尚未載入設定，點按載入","設定未読込、タップで読込","Не загружено – нажмите"},
            {"Turn guidance","Abbiegehinweise","Guidage","Indicazioni di svolta","Indicaciones de giro","转向提示","轉向提示","進路案内","Подсказки поворотов"},
            {"Next turn and distance","Nächste Abbiegung, Entfernung","Prochain virage et distance","Prossima svolta e distanza","Próximo giro y distancia","下一个转向和距离","下一個轉向和距離","次の進路と距離","Следующий поворот и расстояние"},
            {"Map zoom","Kartenzoom","Zoom de la carte","Zoom mappa","Zoom del mapa","地图缩放","地圖縮放","地図ズーム","Масштаб карты"},
            {"Allow map zoom","Kartenzoom erlauben","Autoriser le zoom","Consenti lo zoom","Permitir zoom del mapa","允许缩放地图","允許縮放地圖","地図のズームを許可","Разрешить масштабирование"},
            {"Vehicle data","Fahrzeugdaten","Données du véhicule","Dati del veicolo","Datos del vehículo","车辆数据","車輛資料","車両データ","Данные автомобиля"},
            {"Range and fuel · after reconnect","Tank, Reichweite · neu verbinden","Autonomie · reconnexion","Autonomia, carburante · ricollega","Autonomía, gasolina · reconectar","续航和油量 · 重连后生效","續航和油量 · 重連後生效","航続距離と燃料 · 再接続後","Запас хода, бак · переподключить"},
            {"Car app","Fahrzeug-App","App du véhicule","App del veicolo","App del vehículo","车辆 App","車輛 App","車両アプリ","Приложение авто"},
            {"Wireless only · after reconnect","Nur WLAN · neu verbinden","Sans fil seul · reconnexion","Solo wireless · ricollega","Solo inalámbrico · reconectar","仅无线 · 重连后生效","僅無線 · 重連後生效","ワイヤレスのみ · 再接続後","Только беспров. · после переподкл."},
            {"Motion data","Bewegungsdaten","Données de mouvement","Dati di movimento","Datos de movimiento","运动数据","運動資料","モーションデータ","Данные движения"},
            {"Steadier map · after reconnect","Ruhigere Karte · neu verbinden","Carte plus stable · reconnexion","Mappa più stabile · ricollega","Mapa más estable · reconectar","让地图定位更稳定 · 重连后生效","讓地圖定位更穩定 · 重連後生效","地図位置を安定化 · 再接続後","Стабильнее карта · переподключить"},
            {"Cluster display","Kombi-Display","Écran du combiné","Display del quadro","Pantalla del cuadro","仪表盘显示屏","儀錶板顯示屏","メーターディスプレイ","Дисплей панели"},
            {"Standard","Standard","Standard","Standard","Estándar","标准","標準","標準","Стандарт"},
            {"Cayenne 958","Cayenne 958","Cayenne 958","Cayenne 958","Cayenne 958","Cayenne 958","Cayenne 958","Cayenne 958","Cayenne 958"},
            {"Standard · after reconnect","Standard · neu verbinden","Standard · reconnexion","Standard · ricollega","Estándar · reconectar","标准 · 重连后生效","標準 · 重連後生效","標準 · 再接続後","Стандарт · после переподключения"},
            {"Cayenne 958 · after reconnect","Cayenne 958 · neu verbinden","Cayenne 958 · reconnexion","Cayenne 958 · ricollega","Cayenne 958 · reconectar","Cayenne 958 · 重连后生效","Cayenne 958 · 重連後生效","Cayenne 958 · 再接続後","Cayenne 958 · после переподкл."},
            {"Saved - reconnect CarPlay to apply","Gespeichert. CarPlay neu verbinden.","Enregistré. Reconnectez CarPlay.","Salvato. Ricollega CarPlay.","Guardado. Reconecta CarPlay.","已保存，请重新连接 CarPlay","已儲存，請重新連接 CarPlay","保存済み。CarPlay を再接続","Сохранено. Переподключите CarPlay."},
            {"Cluster map and options","Kombi-Karte und Optionen","Carte au combiné et options","Mappa nel quadro e opzioni","Mapa del cuadro y opciones","仪表盘地图和选项","儀錶板地圖和選項","メーター地図とオプション","Карта на панели и опции"},
            {"Version","Version","Version","Versione","Versión","版本","版本","バージョン","Версия"},
            {"Wi-Fi video bundling","WLAN-Videobündelung","Regroupement vidéo Wi-Fi","Aggregazione video Wi-Fi","Agrupación de vídeo Wi-Fi","Wi-Fi 视频聚合","Wi-Fi 視訊聚合","Wi-Fi 映像集約","Группировка видео Wi-Fi"},
            {"Experimental · next hotspot start","Experimentell · nächster WLAN-Start","Expérimental · prochain Wi-Fi","Sperimentale · prossimo avvio Wi-Fi","Experimental · próximo inicio Wi-Fi","实验性 · 下次热点启动后生效","實驗性 · 下次熱點啟動後生效","試験的 · 次回 Wi-Fi 起動後","Эксперимент · со след. запуска Wi-Fi"},
            {"Wireless start wait","WLAN-Startwartezeit","Attente démarrage sans fil","Attesa avvio wireless","Espera de inicio inalámbrico","无线启动等待","無線啟動等待","ワイヤレス開始待ち","Ожид. беспроводного вкл."},
            {"Navigation start wait","Navi-Startwartezeit","Attente démarrage navigation","Attesa avvio navigazione","Espera de inicio de navegación","导航启动等待","導航啟動等待","ナビ起動待ち","Ожид. запуска навигации"},
            {"CarPlay before navigation","CarPlay vor Navigation","CarPlay avant la navigation","CarPlay prima della navigazione","CarPlay antes que la navegación","CarPlay 先于导航启动","CarPlay 先於導航啟動","ナビより先に CarPlay","CarPlay до навигации"},
            {"Experimental · next PCM start","Experimentell · nächster PCM-Start","Expérimental · prochain démarrage PCM","Sperimentale · prossimo avvio PCM","Experimental · próximo inicio del PCM","实验性 · 下次 PCM 启动后生效","實驗性 · 下次 PCM 啟動後生效","試験的 · 次回 PCM 起動後","Эксперимент · со след. запуска PCM"},
            {"Buffered music","Gepufferte Musik","Musique en mémoire tampon","Musica bufferizzata","Música con búfer","缓冲音乐","緩衝音樂","バッファ再生の音楽","Буферизованная музыка"},
            {"Buffered music (5.1 Atmos)","Gepufferte Musik (5.1 Atmos)","Musique en mémoire tampon (5.1 Atmos)","Musica bufferizzata (5.1 Atmos)","Música con búfer (5.1 Atmos)","缓冲音乐（5.1 Atmos）","緩衝音樂（5.1 Atmos）","バッファ再生の音楽 (5.1 Atmos)","Буферизованная музыка (5.1 Atmos)"},
            {"Experimental · next CarPlay session","Experimentell · nächste CarPlay-Sitzung","Expérimental · prochaine session CarPlay","Sperimentale · prossima sessione CarPlay","Experimental · próxima sesión de CarPlay","实验性 · 下次 CarPlay 连接后生效","實驗性 · 下次 CarPlay 連線後生效","試験的 · 次回 CarPlay 接続後","Эксперимент · со след. сеанса CarPlay"},
            {"Not available on this PCM version","Auf dieser PCM-Version nicht verfügbar","Indisponible sur cette version du PCM","Non disponibile su questa versione PCM","No disponible en esta versión del PCM","此 PCM 版本不支持","此 PCM 版本不支援","この PCM バージョンでは利用不可","Недоступно в этой версии PCM"},
            {"%s s · next start","%s s · nächster Start","%s s · prochain démarrage","%s s · prossimo avvio","%s s · próximo arranque","%s 秒 · 下次启动生效","%s 秒 · 下次啟動生效","%s 秒 · 次回起動時","%s с · при след. запуске"},
            {"%s s","%s s","%s s","%s s","%s s","%s 秒","%s 秒","%s 秒","%s с"},
            {"%s s (default)","%s s (Standard)","%s s (par défaut)","%s s (predefinito)","%s s (predeterminado)","%s 秒（默认）","%s 秒（預設）","%s 秒（標準）","%s с (по умолч.)"},
            {"Wired","Kabelgebunden","Filaire","Cablato","Con cable","有线","有線","有線","Проводной"},
            {"Wireless","Kabellos","Sans fil","Wireless","Inalámbrico","无线","無線","ワイヤレス","Беспроводной"},
            {"Connect Wireless CarPlay","Wireless CarPlay verbinden","Connecter CarPlay sans fil","Collega CarPlay wireless","Conectar CarPlay inalámbrico","连接无线 CarPlay","連接無線 CarPlay","ワイヤレス CarPlay を接続","Подключить беспров. CarPlay"},
            {"Tap, then pick this car on iPhone","Tippen, Auto am iPhone wählen","Touchez et choisissez sur iPhone","Tocca, poi scegli l’auto su iPhone","Toca y elige el coche en el iPhone","点按后在 iPhone 上选择本车","點按後在 iPhone 上選擇本車","タップして iPhone で車を選択","Нажмите и выберите авто на iPhone"},
            {"Visible · %t · tap to stop","Sichtbar %t · tippen zum Beenden","Visible · %t · toucher : arrêt","Visibile · %t · tocca per fermare","Visible · %t · toca para parar","可被发现 · %t · 点按停止","可被發現 · %t · 點按停止","検出可能 · %t · タップで停止","Виден · %t · нажмите: стоп"},
            {"Paired - starting CarPlay","Gekoppelt – CarPlay startet","Associé – démarrage de CarPlay","Associato – avvio di CarPlay","Vinculado: iniciando CarPlay","已配对，正在启动 CarPlay","已配對，正在啟動 CarPlay","ペアリング済み。起動中…","Сопряжено – запуск CarPlay"},
            {"CarPlay connected","CarPlay verbunden","CarPlay connecté","CarPlay connesso","CarPlay conectado","CarPlay 已连接","CarPlay 已連接","CarPlay 接続済み","CarPlay подключён"},
            {"Timed out - tap to try again","Zeit abgelaufen – erneut tippen","Délai dépassé – réessayez","Tempo scaduto – tocca di nuovo","Tiempo agotado: toca de nuevo","已超时，点按重试","已逾時，點按重試","タイムアウト。タップで再試行","Время вышло – нажмите снова"},
            {"Stopped","Beendet","Arrêté","Interrotto","Detenido","已停止","已停止","停止済み","Остановлено"},
            {"Bluetooth not ready - try again","Bluetooth nicht bereit – nochmal","Bluetooth pas prêt – réessayez","Bluetooth non pronto – riprova","Bluetooth no listo: reinténtalo","蓝牙未就绪，请重试","藍牙未就緒，請重試","Bluetooth 準備中。再試行","Bluetooth не готов – повторите"},
            {"Wireless CarPlay not installed","Wireless CarPlay nicht installiert","CarPlay sans fil non installé","CarPlay wireless non installato","CarPlay inalámbrico no instalado","未安装无线 CarPlay","未安裝無線 CarPlay","ワイヤレス CarPlay 未導入","Беспроводной CarPlay не установлен"},
            {"Database not loaded","Einstellungen nicht geladen","Réglages non chargés","Impostazioni non caricate","Ajustes sin cargar","尚未加载设置","尚未載入設定","設定未読込","Настройки не загружены"},
            {"Settings loaded","Einstellungen geladen","Réglages chargés","Impostazioni caricate","Ajustes cargados","设置已加载","設定已載入","設定を読み込みました","Настройки загружены"},
            {"Saving settings...","Wird gespeichert…","Enregistrement…","Salvataggio…","Guardando…","正在保存…","正在儲存…","保存中…","Сохранение…"},
            {"Settings saved","Einstellungen gespeichert","Réglages enregistrés","Impostazioni salvate","Ajustes guardados","设置已保存","設定已儲存","設定を保存しました","Настройки сохранены"},
            {"Saved ON - reconnect CarPlay to apply","Ein. CarPlay neu verbinden.","Activé. Reconnectez CarPlay.","Attivato. Ricollega CarPlay.","Activado. Reconecta CarPlay.","已开启，请重新连接 CarPlay","已開啟，請重新連接 CarPlay","オンで保存。CarPlay を再接続","Включено. Переподключите CarPlay."},
            {"Saved OFF - reconnect CarPlay to apply","Aus. CarPlay neu verbinden.","Désactivé. Reconnectez CarPlay.","Disattivato. Ricollega CarPlay.","Desactivado. Reconecta CarPlay.","已关闭，请重新连接 CarPlay","已關閉，請重新連接 CarPlay","オフで保存。CarPlay を再接続","Выключено. Переподключите CarPlay."},
            {"Unable to save settings","Speichern fehlgeschlagen","Échec de l’enregistrement","Salvataggio non riuscito","No se pudo guardar","无法保存设置","無法儲存設定","設定を保存できません","Не удалось сохранить"},
            {"Settings unavailable - try again","Nicht verfügbar. Erneut versuchen.","Indisponible. Réessayez.","Non disponibile. Riprova.","No disponible. Reinténtalo.","设置暂不可用，请重试","設定暫時無法使用，請重試","設定を利用できません。再試行","Недоступно. Повторите попытку."},
            {"Switch not saved - try again","Nicht gespeichert. Erneut versuchen.","Non enregistré. Réessayez.","Non salvato. Riprova.","No guardado. Reinténtalo.","开关未保存，请重试","開關未儲存，請重試","保存できませんでした。再試行","Не сохранено. Повторите попытку."},
        };
        final int column;
        Text(Locale locale) {
            String language=locale.getLanguage(),country=locale.getCountry();
            column="zh".equals(language)?("TW".equals(country)||"HK".equals(country)||"MO".equals(country)?6:5):
                "ja".equals(language)?7:"ru".equals(language)?8:"de".equals(language)?1:"fr".equals(language)?2:"it".equals(language)?3:"es".equals(language)?4:0;
        }
        /** The string for an English key; the key itself if the table lacks it. */
        String t(String en) {
            for(int i=0;i<S.length;i++)if(S[i][0].equals(en))return column<S[i].length?S[i][column]:en;
            return en;
        }
        String title() {return t("CarPlay settings");}
        String heading(int id) {
            switch(id) {
                case CLUSTER: return t("Cluster map");
                case MODE: return t("Cluster view");
                case SPEED: return t("Speed limit");
                case ETA: return t("Arrival time");
                case PROFILE: return t("Cluster display");
                case FLAG_ROW: return t("Vehicle data");
                case FLAG_ROW+1: return t("Car app");
                case FLAG_ROW+2: return t("Motion data");
                case FLAG_ROW+3: return t("Map zoom");
                case FLAG_ROW+4: return t("Turn guidance");
                case AGGR: return t("Wi-Fi video bundling");
                case EARLY: return t("CarPlay before navigation");
                case SPATIAL: return surroundAmplifier()?t("Buffered music (5.1 Atmos)"):t("Buffered music");
                case VERSION: return t("Version");
                case WAIT: return t("Wireless start wait");
                case NAV_WAIT: return t("Navigation start wait");
                default: return t("Connect Wireless CarPlay");
            }
        }
        /** The start wait subtitle and popup choice: "10 s"; "1 s (default)" with mark (0.8.5-rc2). */
        String waitName(int seconds){return waitName(seconds,false);}
        String waitName(int seconds,boolean mark){return choiceName(0,seconds,mark);}
        /** A Flags choice c (0 start wait, 1 navigation wait): "10 s"; Flags.CHOICE_DEFAULTS[c] with mark "(default)". */
        String choiceName(int c,int seconds,boolean mark){return seconds(mark && seconds==Flags.CHOICE_DEFAULTS[c]?"%s s (default)":"%s s",seconds);}
        /** The navigation wait subtitle: "3 s · next start" (0.7.18). */
        String navWaitName(int seconds){return seconds("%s s · next start",seconds);}
        String seconds(String key,int seconds) {
            String text=t(key);int at=text.indexOf("%s");
            return at<0?seconds+" "+text:text.substring(0,at)+seconds+text.substring(at+2);
        }
        /** The Version subtitle: "v0.7.7 · Wired" or "v0.7.7 · Wireless"; Unavailable without a record. */
        String version(String[] record) {
            if(record==null)return t("Unavailable");
            return "v"+record[0]+" · "+("alt-screen".equals(record[1])?t("Wired"):t("Wireless"));
        }
        /** Mode names in popup order: 0 map only, 1 instructions only, 2 map + instructions. */
        String modeName(int choice) {
            return choice==0?t("Map only"):choice==1?t("Instructions only"):t("Map + instructions");
        }
        /** Cluster display names in popup order: 0 standard, 1 Cayenne 958. */
        String profileName(int choice) {return choice==1?t("Cayenne 958"):t("Standard");}
        /** The Connect Wireless CarPlay subtitle for Pcm4acPairWindow.view(). */
        String pair(int[] view) {
            switch(view[0]) {
                case Pcm4acPairWindow.OPEN: {
                    int s=Math.max(0,view[1]);String time=(s/60)+":"+(s%60<10?"0":"")+(s%60);
                    String text=t("Visible · %t · tap to stop");int at=text.indexOf("%t");
                    return at<0?text:text.substring(0,at)+time+text.substring(at+2);
                }
                case Pcm4acPairWindow.PAIRED: return t("Paired - starting CarPlay");
                case Pcm4acPairWindow.CARPLAY: case Pcm4acPairWindow.BUSY: return t("CarPlay connected");
                case Pcm4acPairWindow.TIMEOUT: return t("Timed out - tap to try again");
                case Pcm4acPairWindow.STOPPED: return t("Stopped");
                case Pcm4acPairWindow.FAILED: return t("Bluetooth not ready - try again");
                case Pcm4acPairWindow.UNAVAILABLE: return t("Wireless CarPlay not installed");
                default: return t("Tap, then pick this car on iPhone");
            }
        }
        String result(String english) {
            if(english.startsWith("ERROR "))return column==0?english:t("Unable to save settings");
            return t(english);
        }
    }

    static Label label(int x,int y,int w,int h,int font,int baseline,int[] colors) {
        Label l=new Label(x,y,w,h);
        LabelRenderer r=new LabelRenderer(l);r.setFonts(FontFactory.getFonts(font));
        if(colors!=null)r.setColors(colors);
        l.setRenderer(r);l.setYBaseline(baseline);
        return l;
    }

    /**
     * Subtitle height as the stock MultiLine (20,0,438x72, line spacing 30, 2
     * lines) sets it: doCheckedHeightChange gives max(1, 72-(2-lines)*30), so
     * 42 for one line and 72 for two ("" is one empty line, as
     * StringUtility.wrapOnLineBreak); notifyParentSizeChange then passes the
     * difference to the VGroup (changeMenuItemHeightAndNotifyParent), which
     * resizes the Button and tells the list (menuItemSizeChanged): items of
     * 90 and 120. The second line is hidden for one line.
     */
    static final int SUBTITLE_MAX=72,SUBTITLE_SPACING=30;
    static int subtitleHeight(int lines) {
        return Math.max(1,SUBTITLE_MAX-(2-Math.min(2,Math.max(0,lines)))*SUBTITLE_SPACING);
    }
    static void sizeSubtitle(Widget box,Label second,int lines) {
        second.setVisible(lines>=2);
        int d=subtitleHeight(lines)-box.getHeight();
        if(d==0)return;
        box.setH(box.getHeight()+d);
        Widget parent=box.getParent();
        if(parent instanceof VGroup)((VGroup)parent).changeMenuItemHeightAndNotifyParent(d);
    }

    static final class Entry extends Button {
        final Panel panel;final Label heading;final WidgetContainer description;final Label line1,line2;
        boolean descriptionFailed;
        Entry(Panel panel) {
            super(0,0,478,120);
            this.panel=panel;
            setWidgetName("pcm4ac-page-row--1");setLongPressTime(0);
            setRenderer(new GroupButtonRenderer(this));
            // The stock CAR landing list item (CarScreenBag3.carSettingsCar,
            // e.g. groupButtonSportIndividual): Button 478x120 > VGroup 478x120
            // (spacing 0,0,0) > HGroup 478x52 (20,...) > heading Label 438x48
            // font 1 baseline 39; then (stock) MultiLine 20,0,438x72 font 7,
            // line spacing 30, 2 lines, holding the info Label 438x35 font 7
            // baseline 25, colours getColorArray(2); here two plain Labels.
            VGroup column=new VGroup(0,0,478,120);
            column.setRenderer(new VGroupRenderer(column));
            column.setItemSpacing(new int[]{0,0,0});
            HGroup line=new HGroup(0,0,478,52);
            line.setRenderer(new HGroupRenderer(line));
            line.setItemSpacing(new int[]{20,0});
            heading=new Label(0,0,438,48);
            LabelRenderer renderer=new LabelRenderer(heading);
            renderer.setFonts(FontFactory.getFonts(1));heading.setRenderer(renderer);
            heading.setButtonType(1);heading.setTouchAreaMode(1);heading.setYBaseline(39);
            heading.setText(panel.labels.title());
            line.add(heading);column.add(line);
            // 0.6.11: the subtitle as two plain Labels at the MultiLine's place
            // (20,0,438x72) and line positions, as Row (0.6.10): the MultiLine
            // line Labels went blank in the stock list. A failure leaves the
            // heading-only entry (0.6.6 look).
            WidgetContainer text=null;Label a=null,b=null;
            try {
                text=new WidgetContainer(20,0,438,72);
                text.setRenderer(new WidgetContainerRenderer(text));
                a=label(0,0,438,35,7,25,INFO_COLORS);a.setTouchAreaMode(1);
                b=label(0,30,438,35,7,25,INFO_COLORS);b.setTouchAreaMode(1);
                text.add(a);text.add(b);
                column.add(text);
            }catch(Throwable failure){text=null;a=b=null;descriptionFailed=true;health("ERROR entry description "+where(failure));}
            description=text;line1=a;line2=b;
            panel.entry=this;
            add(column);
            describe(panel.labels.t("Cluster map and options"));
        }
        /** Up to two lines ("\n"); Label.setText is safe before connect (as the heading). */
        void describe(String value) {
            if(line1==null)return;
            String v=value==null?"":value;int nl=v.indexOf('\n');
            try {
                line1.setText(nl<0?v:v.substring(0,nl));line2.setText(nl<0?"":v.substring(nl+1));
                sizeSubtitle(description,line2,nl<0?1:2);
            }catch(Throwable failure){
                if(!descriptionFailed)health("ERROR entry description "+where(failure));
                descriptionFailed=true;
            }
        }
        /** The subtitle as shown ("" without one). */
        String subtitle() {
            if(line1==null)return "";
            String x=line1.getText(),y=line2.getText();
            if(x==null)x="";
            return y==null || y.length()==0?x:x+"\n"+y;
        }
        /** "1" when the subtitle has text, else "0". */
        String subtitleFlag() {
            try {return subtitle().length()>0?"1":"0";}catch(Throwable failure){return "0";}
        }
        public void fireEvent(){
            try {panel.show();}
            catch(Throwable failure){health("ERROR action "+where(failure));}
        }
    }
    static final class Panel extends ListMenu implements Pcm4acSettings.UiListener {
        final ListMenu stock;final Label title,status;final Row[] rows=new Row[ROWS];final Text labels=new Text(displayLocale());
        final Flags flags=new Flags();final Popup popup,profiles,waits,navWaits;
        /** The cockpit picture of this screen; null keeps the stock car picture (0.6.1 look). */
        Cockpit cockpit;
        /** The CAR-list entry that opens this page (set by Entry). */
        Entry entry;
        String stockTitle;boolean open,stockVisible,flagFailed,uiRefused;
        private boolean refreshQueued,recheckScheduled,shownSaving;private long queuedAt;
        /** 0.6.7: while a save is shown, the page re-checks at most this often. */
        static long RECHECK_MS=700;
        /** A queued refresh older than this is taken as lost and posted again. */
        static long LOST_MS=1000;
        Panel(ListMenu stock,Widget title) {
            // The stock CAR settings list place: 481 wide beside the car picture.
            super(stock.getX(),stock.getY(),stock.getWidth(),stock.getHeight());
            this.stock=stock;this.title=title instanceof Label?(Label)title:null;
            setWidgetName(MARKER);setElementsPerPage(3);setRestoreFocusOnReEntry(true);
            setDDSFocusPriority(stock.getDDSFocusPriority()+1);
            ListMenuRenderer renderer=new ListMenuRenderer(this);setRenderer(renderer);
            renderer.setBitmapIds(new int[]{85,850,420,421});
            renderer.setBitmapWidths(new int[]{800,1,1,1});renderer.setBitmapHeights(new int[]{2,1,9,9});
            for(int i=0;i<ORDER.length;i++){int id=ORDER[i];rows[id]=new Row(this,id);add(rows[id]);}
            // Save status, right-aligned in the title bar (stock info label: font 2, CAR colour 2).
            status=label(300,7,480,35,2,28,INFO_COLORS);status.setWidgetName(STATUS);status.setHAlign(2);
            popup=new Popup(this,Popup.VIEW);profiles=new Popup(this,Popup.DISPLAY);waits=new Popup(this,Popup.WAIT);navWaits=new Popup(this,Popup.NAV_WAIT);
            refresh();status.setVisible(false);setVisible(false);
        }
        public void changed() {
            // The database worker never touches widgets. Reuse the stock HMI
            // dispatcher; at most one refresh event is retained for this page.
            // 0.6.7 (emulator: page stuck on "Saving" after a popup choice
            // although the save had finished): a posted refresh can be lost;
            // one queued longer than LOST_MS no longer blocks a new post.
            long now=System.currentTimeMillis();
            synchronized(this){if(refreshQueued && now>=queuedAt && now-queuedAt<LOST_MS)return;refreshQueued=true;queuedAt=now;}
            boolean posted=false;
            try {
                if(Widget.hmiService==null)throw new IllegalStateException("HMI dispatcher unavailable");
                Widget.hmiService.getEventDispatcher().postEvent(new RunnableEvent(new Runnable(){public void run(){
                    try {if(open)refresh();}
                    finally {synchronized(Panel.this){refreshQueued=false;}}
                }}));
                posted=true;
            }catch(Throwable failure){health("ERROR refresh "+where(failure));}
            finally {if(!posted)synchronized(this){refreshQueued=false;}}
        }
        /** True while the page shows a save in progress. */
        static boolean saving() {
            return Pcm4acSettings.uiBusy() || "Saving settings...".equals(Pcm4acSettings.currentResult());
        }
        /** 0.6.7 safety net: while the page is open and a save is in progress
         * or still shown, one timer thread asks for a refresh through the HMI
         * dispatcher (changed()) every RECHECK_MS; it ends once a refresh has
         * shown the finished state, or the page closes (at most ~7 min). No
         * timer when idle. Widgets are only touched on the HMI dispatcher. */
        void recheck() {
            if(!open || !shownSaving)return;
            synchronized(this){if(recheckScheduled)return;recheckScheduled=true;}
            try {
                Thread timer=new Thread(new Runnable(){public void run(){
                    try {
                        for(int n=0;n<600;n++) {
                            try {Thread.sleep(RECHECK_MS);}catch(InterruptedException stop){return;}
                            boolean busy=saving(),again;
                            synchronized(Panel.this){again=open && (busy || shownSaving || refreshQueued);}
                            if(!again)return;
                            changed();
                        }
                    }finally{synchronized(Panel.this){recheckScheduled=false;}}
                }},"pcm4ac-page-recheck");
                timer.setDaemon(true);timer.start();
            }catch(Throwable failure){synchronized(this){recheckScheduled=false;}health("ERROR recheck "+where(failure));}
        }
        /** Popup order of the current mode: 0 map only, 1 instructions only, 2 map + instructions. */
        static int choice(int p){return (p&3)==1?0:(p&3)==2?1:2;}
        void refresh() {
            int p=Pcm4acSettings.currentProfile();boolean known=p>=0,busy=Pcm4acSettings.uiBusy();
            boolean showing=saving(),saved;synchronized(this){saved=shownSaving && !showing;shownSaving=showing;}
            for(int i=0;i<ORDER.length;i++)rows[ORDER[i]].text.setText(labels.heading(ORDER[i]));
            rows[CLUSTER].checked(known && (p&256)!=0);
            rows[CLUSTER].describe(known?labels.t("Show the map in the cluster"):labels.t("Settings not loaded - tap to load"));
            // The row opens the choice popup; it shows only the current mode (0.6.2).
            rows[MODE].describe(known?labels.modeName(choice(p)):labels.t("Unavailable"));
            rows[SPEED].checked(known && (p&12)==4);rows[SPEED].describe(policy(p,2,"Show CarPlay speed limit"));
            rows[ETA].checked(known && (p&48)==16);rows[ETA].describe(policy(p,4,"Arrival time and distance left"));
            boolean[] on=flags.current(System.currentTimeMillis());
            // Phone-side switches: what it does, then " · after reconnect", one
            // line in the stock description style (0.6.7 short labels).
            for(int i=0;i<Flags.KEYS.length;i++)rows[FLAG_ROW+i].checked(on[i]);
            rows[FLAG_ROW].describe(labels.t("Range and fuel · after reconnect"));
            rows[FLAG_ROW+1].describe(labels.t("Wireless only · after reconnect"));
            rows[FLAG_ROW+2].describe(labels.t("Steadier map · after reconnect"));
            rows[FLAG_ROW+3].describe(labels.t("Allow map zoom"));
            rows[FLAG_ROW+4].describe(labels.t("Next turn and distance"));
            // Cluster display: the saved profile, then " · after reconnect" (0.6.7 short label style).
            int c=Pcm4acSettings.currentCluster();
            rows[PROFILE].describe(c<0?labels.t("Unavailable"):labels.t(c==1?"Cayenne 958 · after reconnect":"Standard · after reconnect"));
            // 0.6.16: pairing window state; the row stays live while the window is
            // open (a second tap stops it).
            int[] pv=pairView();
            rows[PAIR].describe(labels.pair(pv));
            rows[PAIR].setEnabled(pv[0]!=Pcm4acPairWindow.BUSY && pv[0]!=Pcm4acPairWindow.UNAVAILABLE);
            // 0.7.7: the installed package, read once per page open (show()).
            rows[VERSION].describe(labels.version(record));
            // 0.7.9: the wireless start wait; the wired package has no wireless start.
            boolean wired=record!=null && "alt-screen".equals(record[1]);
            rows[WAIT].describe(wired?labels.t("Wireless CarPlay not installed"):labels.waitName(flags.currentWait(System.currentTimeMillis())));
            rows[WAIT].setEnabled(!wired);
            // 0.7.18: the navigation start wait; lsd.sh reads it only in the wireless package.
            rows[NAV_WAIT].describe(wired?labels.t("Wireless CarPlay not installed"):labels.navWaitName(flags.currentChoice(1,System.currentTimeMillis())));
            rows[NAV_WAIT].setEnabled(!wired);
            // 0.8.4: Wi-Fi video bundling; only the wireless package starts the hotspot overlay.
            rows[AGGR].describe(wired?labels.t("Wireless CarPlay not installed"):labels.t("Experimental · next hotspot start"));
            rows[AGGR].setEnabled(!wired);
            // 0.8.5: CarPlay before navigation; the reordered start-up list ships with the wireless package.
            rows[EARLY].describe(wired?labels.t("Wireless CarPlay not installed"):labels.t("Experimental · next PCM start"));
            rows[EARLY].setEnabled(!wired);
            // Buffered music: only the wireless receiver has it, and only on a firmware the package enables it for.
            boolean spatial=!wired && Flags.spatialAvailable(Flags.readState());
            rows[SPATIAL].describe(wired?labels.t("Wireless CarPlay not installed"):spatial?labels.t("Experimental · next CarPlay session"):labels.t("Not available on this PCM version"));
            rows[SPATIAL].setEnabled(spatial);
            // Unknown profile: only the first item stays live, to load the settings.
            rows[CLUSTER].setEnabled(!busy);
            for(int i=MODE;i<=ETA;i++)rows[i].setEnabled(known && !busy);
            rows[PROFILE].setEnabled(c>=0 && !busy);
            status.setText(flagFailed?labels.t("Switch not saved - try again"):
                uiRefused?labels.t("Settings unavailable - try again"):labels.result(Pcm4acSettings.currentResult()));
            if(popup.open)popup.refresh(p);
            if(profiles.open)profiles.refresh(p);
            if(waits.open)waits.refresh(p);
            if(navWaits.open)navWaits.refresh(p);
            if(open)cockpit(p);
            // 0.6.7: every changed widget repaints, not only the list.
            status.setInvalid(true);
            for(int i=0;i<rows.length;i++)if(rows[i]!=null)rows[i].setInvalid(true);
            setInvalid(true);
            redraw(saved);
            recheck();
        }
        /** 0.6.7 root cause of the page stuck on "Saving": setInvalid only marks
         * widgets; a frame comes from FocusManagerPorsche.redraw (Widget.
         * requestRedraw), a screen change or a RepaintEvent, and idle rendering
         * is off. A refresh from the database callback after the last stock
         * repaint therefore never reached the screen. Ask for one frame while
         * the page is open (never from the constructor, never when closed);
         * after a save also the stock delayed redraw. */
        void redraw(boolean saved) {
            if(!open)return;
            try {
                com.elektrobit.hmi.widgets.manager.TerminalPorsche t=getTerminalImpl();
                if(t!=null) {
                    requestRedraw();
                    if(saved){de.audi.tghu.hmi.porsche.IFocusManagerPorsche f=t.getFocusManager();if(f!=null)f.delayedRedraw();}
                    return;
                }
                t=stock.getTerminalImpl();
                de.audi.atip.hmi.IRootWindow w=t==null?null:t.getRootWindow();
                if(w instanceof de.audi.atip.hmi.AbstractWindow)((de.audi.atip.hmi.AbstractWindow)w).postRepaintEvent();
            }catch(Throwable failure){health("ERROR redraw "+where(failure));}
        }
        /** Pcm4acPairWindow.view(), or UNAVAILABLE when the helper is missing (add-on without wireless). */
        static int[] pairView() {
            try {return Pcm4acPairWindow.view();}
            catch(Throwable missing){return new int[]{Pcm4acPairWindow.UNAVAILABLE,0};}
        }
        String policy(int p,int shift,String description) {
            String d=labels.t(description);
            return p<0?d+"\n"+labels.t("Unavailable"):((p>>shift)&3)==0?d+"\n"+labels.t("Follows the phone"):d;
        }
        String[] record;
        void show() {
            if(open)return;
            flagFailed=false;uiRefused=false;record=installed(INSTALL_RECORD);
            refresh();stockTitle=title==null?null:title.getText();stockVisible=stock.isVisible();
            // The OEM scroll reset moves only the first item. Lay out the
            // entire list before showing it or handing focus back to it.
            resetScrollPos();
            alignToTop();
            updateItemPositions(true,0,true,-1);
            // The page sits where the stock list was; the car picture becomes
            // the cockpit when this screen has one (else it stays).
            stock.setVisible(false);
            setVisible(true);status.setVisible(true);open=true;Pcm4acSettings.observe(this);
            // 0.6.16: the pairing window refreshes the page (countdown, result) through changed().
            try {Pcm4acPairWindow.listen(new Runnable(){public void run(){changed();}});}catch(Throwable missing){}
            if(cockpit!=null) {
                try {cockpit.show();}catch(Throwable failure){dropCockpit(failure);}
            }
            cockpit(Pcm4acSettings.currentProfile());
            if(title!=null)title.setText(labels.title());
            // Ask for a frame of every row now that the page is shown.
            for(int i=0;i<rows.length;i++)if(rows[i]!=null)rows[i].setInvalid(true);
            redraw(false);
            stock.looseFocus();requestDDSFocus(this,getDDSFocusPriority());
            health("OPEN CarPlay page; subtitles="+subtitles()+"; entry-subtitle="+(entry==null?"0":entry.subtitleFlag())+"; "+lastmodeGuard()
                +"; "+(cockpit==null?"cockpit off":cockpit.state()));
        }
        /** "n/m": rows (Back excluded) whose subtitle is not empty. */
        String subtitles() {
            int n=0,m=0;
            for(int i=0;i<rows.length;i++) {
                if(rows[i]==null)continue;
                m++;
                try {if(rows[i].subtitle().length()>0)n++;}catch(Throwable ignored){}
            }
            return n+"/"+m;
        }
        void close(boolean focus) {
            if(!open)return;
            popup.close(false);profiles.close(false);waits.close(false);navWaits.close(false);
            open=false;Pcm4acSettings.unobserve(this);
            try {Pcm4acPairWindow.listen(null);}catch(Throwable missing){}
            setVisible(false);status.setVisible(false);stock.setVisible(stockVisible);
            if(cockpit!=null) {
                try {cockpit.restore();}catch(Throwable failure){dropCockpit(failure);}
            }
            if(title!=null && stockTitle!=null)title.setText(stockTitle);
            if(focus){dropDDSFocus(this);requestDDSFocus(stock,stock.getDDSFocusPriority());}
            health("CLOSED CarPlay page");
        }
        /** The dial preview follows the profile (cluster override and view). */
        void cockpit(int p) {
            if(cockpit==null)return;
            // 0.6.8: the preview (a URI image) drew over the open view popup.
            if(shownPopup()!=null)p=-1;
            try {cockpit.preview(p);}catch(Throwable failure){dropCockpit(failure);}
        }
        /** A cockpit failure: back to the stock car picture for this screen. */
        void dropCockpit(Throwable failure) {
            Cockpit c=cockpit;cockpit=null;
            try {if(c!=null)c.restore();}catch(Throwable ignored){}
            health("ERROR cockpit "+where(failure));
        }
        // While the cluster view popup is open the page ignores touch, without consuming
        // it: the screen dispatches to its children in order and the page was added
        // before the popup, so rows under the popup took the taps (0.6.5).
        public void touchScreenPressed(GestureEvent e,int x,int y){if(shownPopup()==null)super.touchScreenPressed(e,x,y);}
        public void touchScreenReleased(GestureEvent e,int x,int y){if(shownPopup()==null)super.touchScreenReleased(e,x,y);}
        public void touchScreenMoved(GestureEvent e,int x,int y){if(shownPopup()==null)super.touchScreenMoved(e,x,y);}
        public void touchScreenFlicked(GestureEvent e,int x,int y){if(shownPopup()==null)super.touchScreenFlicked(e,x,y);}
        /** The open choice popup, or null. */
        Popup shownPopup(){return popup.open?popup:profiles.open?profiles:waits.open?waits:navWaits.open?navWaits:null;}
        /** Hands the knob back to the page after the popup closes. */
        void refocus(){requestDDSFocus(this,getDDSFocusPriority());}
        void selected(int id) {
            if(id==VERSION)return;
            if(id==WAIT){waits.show(Pcm4acSettings.currentProfile());return;}
            if(id==NAV_WAIT){navWaits.show(Pcm4acSettings.currentProfile());return;}
            if(id==PAIR) {
                Pcm4acPairWindow.toggle();refresh();
                health("PAIR "+pairView()[0]);
                return;
            }
            if(id==SPATIAL && !Flags.spatialAvailable(Flags.readState())){refresh();return;}
            if(id>=FLAG_ROW && id<FLAG_ROW+Flags.KEYS.length) {
                // The root keeper applies the request within about 10 s; the
                // switch shows the requested state meanwhile (Flags.current).
                int i=id-FLAG_ROW;long now=System.currentTimeMillis();
                boolean next=!flags.current(now)[i];
                flagFailed=!flags.request(i,next,now);refresh();
                health((flagFailed?"NOT QUEUED ":"QUEUED ")+Flags.KEYS[i]+"="+(next?1:0));
                return;
            }
            int p=Pcm4acSettings.currentProfile();
            if(id==MODE){if(p>=0 && !Pcm4acSettings.uiBusy())popup.show(p);else refresh();return;}
            if(id==PROFILE){if(Pcm4acSettings.currentCluster()>=0 && !Pcm4acSettings.uiBusy())profiles.show(p);else refresh();return;}
            String action;
            if(id==CLUSTER && p<0)action="migrate";
            else if(p<0 || Pcm4acSettings.uiBusy()){refresh();return;}
            else if(id==CLUSTER)action=(p&256)==0?"override-on":"override-off";
            else if(id==SPEED)action=(p&12)==4?"cluster-speed-off":"cluster-speed-on";
            else action=(p&48)==16?"cluster-eta-off":"cluster-eta-on";
            apply(action);
        }
        /** Queues wait=seconds for the keeper (0.7.9). */
        void chooseWait(int seconds){chooseWait(0,seconds);}
        /** Queues Flags choice c (wait= or navwait=, 0.7.18) for the keeper. */
        void chooseWait(int c,int seconds) {
            long now=System.currentTimeMillis();
            flagFailed=!flags.requestChoice(c,seconds,now);uiRefused=false;refresh();
            health((flagFailed?"NOT QUEUED ":"QUEUED ")+Flags.CHOICE_KEYS[c]+"="+seconds);
        }
        void apply(String action) {
            boolean accepted=Pcm4acSettings.selectFromUi(action);uiRefused=!accepted;flagFailed=false;refresh();
            health(accepted?"QUEUED "+action:"NOT QUEUED "+action);
        }
    }
    static final class Tick extends Button {
        final Panel panel;final int index;Popup owner;
        /** A stock checkbox (CarScreenBag: 54x46 in the item's HGroup), or a
         * single-choice tick (1085/1086, the stock A/C air distribution list). */
        Tick(Panel panel,int index,boolean choice) {
            super(0,choice?11:6,choice?45:54,46);this.panel=panel;this.index=index;setLongPressTime(0);
            CheckBoxRenderer renderer=new CheckBoxRenderer(this);setRenderer(renderer);
            // Exact stock Porsche tick assets, not text glyphs.
            renderer.setBitmapIds(choice?new int[]{1085,1086,1601,1602}:new int[]{1083,1084,1603,1604});
            renderer.setBitmapWidths(new int[]{45,45,45,45});renderer.setBitmapHeights(new int[]{46,46,46,46});
        }
        void checked(boolean value) {
            int next=value?CHOICE_VALUE_CHECKT:CHOICE_VALUE_UNCHECKT;
            if(modelValue!=next){modelValue=next;getRenderer().update(FLAG_CHOICE_VALUE_CHANGED);setInvalid(true);}
        }
        public void fireEvent(){
            try{if(index<0)owner.chosen(-1-index);else panel.selected(index);}
            catch(Throwable failure){health("ERROR action "+where(failure));}
        }
    }
    /** One stock CAR settings item (478x120). */
    static final class Row extends Button {
        final Panel panel;final int index;final Label text,line1,line2;final WidgetContainer description;final Tick tick;
        Row(Panel panel,int index) {
            super(0,0,478,120);this.panel=panel;this.index=index;
            setWidgetName("pcm4ac-page-row-"+index);setLongPressTime(0);
            setRenderer(new GroupButtonRenderer(this));
            boolean switchable=index==CLUSTER || index==SPEED || index==ETA || (index>=FLAG_ROW && index<FLAG_ROW+Flags.KEYS.length);
            tick=switchable?new Tick(panel,index,false):null;
            VGroup column=new VGroup(0,0,478,120);column.setRenderer(new VGroupRenderer(column));
            column.setItemSpacing(new int[]{0,0,0});
            HGroup line=new HGroup(0,0,478,52);line.setRenderer(new HGroupRenderer(line));
            line.setItemSpacing(tick!=null?new int[]{20,13,0}:new int[]{20,0});
            text=label(0,0,tick!=null?389:438,48,1,39,null);
            text.setButtonType(1);text.setTouchAreaMode(1);
            line.add(text);if(tick!=null)line.add(tick);
            // Subtitle: two plain Labels in a container at the MultiLine's place
            // (20,0,438x72), at its line positions (spacing 30, 35-tall template).
            description=new WidgetContainer(20,0,438,72);
            description.setRenderer(new WidgetContainerRenderer(description));
            line1=label(0,0,438,35,7,25,INFO_COLORS);line1.setTouchAreaMode(1);
            line2=label(0,30,438,35,7,25,INFO_COLORS);line2.setTouchAreaMode(1);
            description.add(line1);description.add(line2);
            column.add(line);column.add(description);add(column);
        }
        void checked(boolean value){if(tick!=null)tick.checked(value);}
        boolean descriptionFailed;
        /** Up to two lines ("\n"); Label.setText is safe before connect (the headings). */
        void describe(String value) {
            String v=value==null?"":value;int nl=v.indexOf('\n');
            try {
                line1.setText(nl<0?v:v.substring(0,nl));line2.setText(nl<0?"":v.substring(nl+1));
                sizeSubtitle(description,line2,nl<0?1:2);
            }catch(Throwable failure){
                if(!descriptionFailed)health("ERROR row description "+where(failure));
                descriptionFailed=true;
            }
        }
        /** The subtitle as shown (line2 after a "\n" when present). */
        String subtitle() {
            String a=line1.getText(),b=line2.getText();
            if(a==null)a="";
            return b==null || b.length()==0?a:a+"\n"+b;
        }
        public void fireEvent() {
            try {panel.selected(index);}catch(Throwable failure){health("ERROR action "+where(failure));}
        }
    }
    /**
     * The cluster view choice, laid out as the stock options popup
     * (CarScreenFactory getPopup: 790x417 at 5,20; title 36,10; close button
     * 715,15 with 394/489; list 17,59, 756 wide; option rows 756x68) and drawn from the stock
     * frame bitmaps 205-213 as plain images (the stock PartialPopup needs the
     * popup manager). Rows are the stock option row: label + choice tick.
     */
    static final class Popup extends WidgetContainer {
        /** VIEW: the cluster view (3 choices); DISPLAY: the cluster display profile (2 choices);
         * WAIT: the wireless start wait (Flags.WAITS, 4 choices, 0.7.9);
         * NAV_WAIT: the navigation start wait (Flags.NAV_WAITS, 4 choices, 0.7.18).
         * WAIT and NAV_WAIT are Flags choice kind-WAIT. */
        static final int VIEW=0,DISPLAY=1,WAIT=2,NAV_WAIT=3;
        final Panel panel;final int kind;final ListMenu list;final Button closer;final Label heading;
        final Button[] choices;final Tick[] ticks;final Label[] names;
        boolean open;
        Popup(Panel panel,int kind) {
            super(5,20,790,417);this.panel=panel;this.kind=kind;setWidgetName(kind==VIEW?POPUP:kind==DISPLAY?PROFILES:kind==WAIT?WAIT_POPUP:NAV_WAIT_POPUP);
            int n=kind==VIEW?3:kind==DISPLAY?2:Flags.CHOICES[kind-WAIT].length;choices=new Button[n];ticks=new Tick[n];names=new Label[n];
            // A stock container renderer, as every stock container has: without one the
            // children's renderers find no parent drawable and the first paint throws
            // (LabelRenderer.initRoot NullPointerException, 0.6.5 cluster view popup).
            setRenderer(new WidgetContainerRenderer(this));
            // Frame: corners 20 wide; header strip 60 tall, body, bottom 30 tall.
            add(image(212,0,0,20,60,1,1));add(image(211,20,0,750,60,750,1));add(image(213,770,0,20,60,1,1));
            add(image(209,0,60,20,327,1,163.5f));add(image(208,20,60,750,327,750,327));add(image(210,770,60,20,327,1,163.5f));
            add(image(206,0,387,20,30,1,1));add(image(205,20,387,750,30,750,1));add(image(207,770,387,20,30,1,1));
            heading=label(36,10,670,50,0,35,null);heading.setText(panel.labels.t(kind==VIEW?"Cluster view":kind==DISPLAY?"Cluster display":kind==WAIT?"Wireless start wait":"Navigation start wait"));add(heading);
            closer=new Button(715,15,51,43){public void fireEvent(){
                try{Popup.this.close(true);}catch(Throwable failure){health("ERROR action "+where(failure));}}};
            closer.setLongPressTime(0);
            GlowButtonRenderer glow=new GlowButtonRenderer(closer);glow.setBitmapIds(new int[]{394,489});
            glow.setBitmapWidths(new int[]{51,51});glow.setBitmapHeights(new int[]{43,43});closer.setRenderer(glow);add(closer);
            list=new ListMenu(17,59,756,340);list.setElementsPerPage(5);
            ListMenuRenderer lr=new ListMenuRenderer(list);list.setRenderer(lr);
            lr.setBitmapIds(new int[]{85,419,420,421});lr.setBitmapWidths(new int[]{800,1,1,1});lr.setBitmapHeights(new int[]{2,1,9,9});
            for(int i=0;i<n;i++) {
                final int choice=i;
                Button row=new Button(0,0,756,68){public void fireEvent(){
                    try{chosen(choice);}catch(Throwable failure){health("ERROR action "+where(failure));}}};
                row.setLongPressTime(0);row.setRenderer(new GroupButtonRenderer(row));
                HGroup line=new HGroup(0,0,756,68);line.setRenderer(new HGroupRenderer(line));line.setItemSpacing(new int[]{21,10,35});
                names[i]=label(20,0,664,68,1,50,null);names[i].setButtonType(1);names[i].setTouchAreaMode(1);
                names[i].setText(kind==VIEW?panel.labels.modeName(i):kind==DISPLAY?panel.labels.profileName(i):panel.labels.choiceName(kind-WAIT,Flags.CHOICES[kind-WAIT][i],true));
                ticks[i]=new Tick(panel,-1-i,true);ticks[i].owner=this;
                line.add(names[i]);line.add(ticks[i]);row.add(line);
                choices[i]=row;list.add(row);
            }
            add(list);setVisible(false);
        }
        static Image image(int bitmap,int x,int y,int w,int h,float sx,float sy) {
            Image i=new Image(x,y,w,h);
            ImageRenderer r=new ImageRenderer(i);r.setBitmapIds(new int[]{bitmap});
            r.setBitmapWidths(new int[]{(int)(w/sx)});r.setBitmapHeights(new int[]{(int)(h/sy)});
            if(sx!=1 || sy!=1){r.setScaleMode(1);r.setScaleX(sx);r.setScaleY(sy);}
            i.setRenderer(r);return i;
        }
        /** The current choice: the view of profile p, or the saved display profile; -1 unknown. */
        int current(int p) {
            if(kind>=WAIT){int[] values=Flags.CHOICES[kind-WAIT];int w=panel.flags.currentChoice(kind-WAIT,System.currentTimeMillis());
                for(int i=0;i<values.length;i++)if(values[i]==w)return i;return -1;}
            return kind==VIEW?(p>=0?Panel.choice(p):-1):Pcm4acSettings.currentCluster();
        }
        String what(){return kind==VIEW?"cluster view":kind==DISPLAY?"cluster display":kind==WAIT?"start wait":"navigation wait";}
        void refresh(int p){int c=current(p);for(int i=0;i<ticks.length;i++)ticks[i].checked(c>=0 && i==c);}
        void show(int p) {
            if(open)return;
            refresh(p);open=true;
            // 0.6.8: no dial preview under the popup, and the popup the
            // last (topmost) child of its screen.
            panel.cockpit(-1);
            topmost();
            setVisible(true);
            list.resetScrollPos();list.alignToTop();list.updateItemPositions(true,0,true,-1);
            panel.looseFocus();requestDDSFocus(list,panel.getDDSFocusPriority()+1);
            health("OPEN "+what()+" popup");
        }
        void close(boolean focus) {
            if(!open)return;
            open=false;setVisible(false);
            if(panel.open)panel.cockpit(Pcm4acSettings.currentProfile());
            if(focus){dropDDSFocus(list);panel.refocus();}
            panel.redraw(false);
            health("CLOSED "+what()+" popup");
        }
        /** Moves the popup to the end of its parent's children (drawn last). */
        void topmost() {
            Widget parent=getParent();
            if(parent==null)return;
            ArrayList children=parent.getChildren();
            if(children.isEmpty() || children.get(children.size()-1)==this)return;
            // Reorder only, as Cockpit.insert does: the widget stays attached.
            if(children.remove(this))children.add(this);
        }
        void chosen(int choice) {
            int p=Pcm4acSettings.currentProfile(),c=current(p);
            close(true);
            // 0.7.9: the start wait goes to the root keeper (Flags), not the settings database
            // (0.7.18: the navigation wait too).
            if(kind>=WAIT){if(choice!=c)panel.chooseWait(kind-WAIT,Flags.CHOICES[kind-WAIT][choice]);else panel.refresh();return;}
            if(c<0 || Pcm4acSettings.uiBusy()){panel.refresh();return;}
            if(choice==c){panel.refresh();return;}
            if(kind==DISPLAY){panel.apply(choice==1?"cluster-profile-cayenne":"cluster-profile-standard");return;}
            panel.apply(choice==0?"cluster-map":choice==1?"cluster-instruction":"cluster-card");
        }
    }

    /**
     * 0.6.2 cockpit picture. While the page is open the stock CAR picture
     * (carImage) is hidden and this screen shows the stock System settings
     * cockpit instead (SettingsScreenFactory$103: Image -58,62 598x379,
     * scale mode 1, one bitmap per car type, the car type from the stock
     * mapper) under our own copy of the System page's fade (0.6.8: built as
     * SettingsScreenFactory$60, 1100203 or the pixel-identical 600150 at 0,50
     * 800x360; the CAR tree's gradientOverlay is a cached shared ref widget,
     * not drawn on this screen at paint time, so 0.6.7 showed no fade at all;
     * if it is a child here it is hidden while the page is shown, so exactly
     * one gradient is drawn), and in the
     * cluster's right dial our own preview of the current Cluster view
     * (Pcm4acPageArt, written to /tmp and loaded by file URI).
     *
     * Fail-safe: no cockpit unless carImage is a stock Image with 16..22 car
     * types and every bitmap file it may show exists; no preview unless its
     * PNG was written and read back intact; an unknown car type keeps the
     * stock picture. Any failure leaves (or puts back) the stock picture.
     */
    static final class Cockpit {
        static String imageRoot="/mnt/app/eso/hmi/lsd/images",artDir="/tmp";
        /** Why the cockpit is on or off (the health line). */
        static String note="cockpit off";
        static final int X=-58,Y=62,W=598,H=379;
        /** The System page's fade bitmap (SettingsScreenFactory$60), else the CAR
         * page's (CarScreenFactory$166); pixel-identical 800x1 strips. */
        static final int[] GRADIENTS={1100203,600150};
        /** Top of the stock bottom bar (CarScreenFactory$206: StatusBar 0,410,800,70).
         * 0.6.7: on the car the cockpit's console (y 410..440) showed through the
         * bar's left side; the picture is now cropped at the bar. */
        static final int BAR_TOP=410,SHOWN_H=BAR_TOP-Y;
        /* 0.7.23: renderer depths. A screen's root composite stacks its
         * children's drawables by depth (lower in front: stock backgrounds
         * 500, list cursor bars 15, lists, labels and the title bar the
         * default 10, list edge shadows 9, scroll bars 6); equal depths stack
         * in attach order. A widget's drawable is attached when it is first
         * painted visible and dropped when the screen is cleaned up, so with
         * the default 10 our fade could land in front of the page's rows
         * (MU0815: open the page, back, open again). Behind every depth-10
         * widget, in front of the backgrounds: fade, then previews, then
         * the cockpit picture. */
        static final int FADE_DEPTH=11,PREVIEW_DEPTH=12,PICTURE_DEPTH=13;
        /* Cockpit bitmap per car type: stock $103 (US 21 types; CN K0816 has the
         * first 16, ER the first 17, P1502 all 22: type 21 shows 1100365). */
        static final int[] COCKPIT={1100157,1100158,1100159,1100159,1100160,1100161,1100162,1100163,1100164,1100262,1100263,
            1100277,1100291,1100292,1100293,1100336,1100354,1100365,1100420,1100387,1100398,1100365};
        /* 0.6.8: the right dial of each car type is Pcm4acPageArt.TYPE_MASK /
         * BOX / SPANS (the visible shape of the stock highlight overlay $102:
         * the tach housing covers its left side); every preview PNG has the
         * size of its mask box and alpha 0 outside the mask. */
        /** The type whose dial mask type 14 (Cayman GT4) uses: CN K0816 shows the
         * Cayman overlay (1100177, type 0); US/ER/P1502 show 1100311, the
         * shape of 1100375 (type 17). */
        static final int GT4_AS=0;
        static int mask(int type){return Pcm4acPageArt.TYPE_MASK[type==14?GT4_AS:type];}
        final Widget car;final Image picture;final Image[] fade;final Image[][] dial;final int types;
        /** The CAR screen's own gradientOverlay (may be null), hidden while shown. */
        final Widget carFade;
        boolean shown,carVisible,carFadeVisible;int type=-1;

        private Cockpit(Widget car,int types,Image[][] dial,int gradient,Widget carFade) {
            this.car=car;this.types=types;this.dial=dial;this.carFade=carFade;
            // Cropped, not scaled: SCALE_NONE (0) draws the bitmap 1:1 at the
            // top-left (align 0,0) of a widget-sized root composite, so the
            // 598x379 cockpit shows only its top SHOWN_H rows. (Mode 1 would
            // size the composite to the whole bitmap.) Same x, y and scale as
            // stock $103, so the dial previews keep their places.
            picture=new Image(X,Y,W,SHOWN_H);picture.setWidgetName("pcm4ac-page-cockpit");
            picture.setHAlign(0);picture.setVAlign(0);
            ImageRenderer r=new ImageRenderer(picture);
            picture.setDependsOnCarModelAndType(true);r.setScaleMode(0);
            int[] ids=new int[types],widths=new int[types],heights=new int[types];
            for(int i=0;i<types;i++){ids[i]=COCKPIT[i];widths[i]=W;heights[i]=H;}
            r.setBitmapIds(ids);r.setBitmapWidths(widths);r.setBitmapHeights(heights);r.setDepth(PICTURE_DEPTH);picture.setRenderer(r);
            // 0.6.8: our own fade, exactly SettingsScreenFactory$60: Image
            // 0,50 800x360, scale mode 1, scaleY 360 of an 800x1 strip.
            Image shade=new Image(0,50,800,360);shade.setWidgetName("pcm4ac-page-fade");
            ImageRenderer g=new ImageRenderer(shade);g.setScaleMode(1);g.setScaleY(360f);
            g.setBitmapIds(new int[]{gradient});g.setBitmapWidths(new int[]{800});g.setBitmapHeights(new int[]{1});
            g.setDepth(FADE_DEPTH);shade.setRenderer(g);
            fade=new Image[]{shade};
        }
        static boolean present(int bitmap) {
            File f=new File(imageRoot+"/"+(bitmap/100000)+"/"+bitmap+".png");
            return f.isFile() && f.length()>0;
        }
        /** Builds and inserts the cockpit right above the stock car picture; null (and the stock look) on any doubt. */
        static Cockpit attach(Widget car) {
            Cockpit c=null;
            try {
                if(!(car instanceof Image) || car.getParent()==null || car.getRenderer()==null){note="cockpit off: no stock car picture";return null;}
                int[] widths=car.getRenderer().getBitmapWidths();
                int types=widths==null?0:widths.length;
                if(types<16 || types>COCKPIT.length){note="cockpit off: "+types+" car types";return null;}
                for(int i=0;i<types;i++)if(!present(COCKPIT[i])){note="cockpit off: bitmap "+COCKPIT[i]+" absent";return null;}
                int gradient=0;
                for(int i=GRADIENTS.length-1;i>=0;i--)if(present(GRADIENTS[i]))gradient=GRADIENTS[i];
                if(gradient==0){note="cockpit off: fade bitmaps absent";return null;}
                c=new Cockpit(car,types,previews(types),gradient,find(car.getParent(),"gradientOverlay"));
                c.restore();
                c.insert();
                note="cockpit "+types+" types"+(c.dial==null?", no dial preview":"");
                return c;
            }catch(Throwable failure) {
                if(c!=null)try{c.detach();}catch(Throwable ignored){}
                note="cockpit off: "+failure.getClass().getName();return null;
            }
        }
        /** The preview images [mask][mode] for the masks of car types 0..types-1
         * (other masks null), at their dial; null if any PNG cannot be written and read back. */
        static Image[][] previews(int types) {
            Image[][] images=new Image[Pcm4acPageArt.BOX.length][];
            for(int t=0;t<types;t++){int k=mask(t);if(images[k]==null)images[k]=new Image[3];}
            for(int s=0;s<images.length;s++)for(int m=0;images[s]!=null && m<3;m++) {
                String path=path(s,m);
                byte[] png=Pcm4acPageArt.png(s,m);
                if(!same(path,png)) {
                    // 0.6.7: written in place (truncate, write, close), then read back.
                    // File.renameTo fails on the unit's j9 (A18/A20), so the old
                    // ".new" + rename never produced a preview there.
                    try {
                        FileOutputStream out=new FileOutputStream(path);
                        try {out.write(png);}finally{out.close();}
                    }catch(IOException failed){return null;}
                    if(!same(path,png))return null;
                }
                int[] box=Pcm4acPageArt.BOX[s];
                Image i=new Image(X+box[0],Y+box[1],box[2],box[3]);i.setWidgetName("pcm4ac-page-dial-"+s+"-"+m);
                ImageRenderer ir=new ImageRenderer(i);ir.setDepth(PREVIEW_DEPTH);i.setRenderer(ir);i.setResourceLocatorToURI(path);
                images[s][m]=i;
            }
            return images;
        }
        /** True if the file holds exactly these bytes. */
        static boolean same(String path,byte[] data) {
            File f=new File(path);
            if(!f.isFile() || f.length()!=data.length)return false;
            try {
                DataInputStream in=new DataInputStream(new FileInputStream(f));
                byte[] got=new byte[data.length];
                try {in.readFully(got);}finally{in.close();}
                for(int i=0;i<data.length;i++)if(got[i]!=data[i])return false;
                return true;
            }catch(IOException failed){return false;}
        }
        ArrayList layers() {
            ArrayList all=new ArrayList();all.add(picture);
            if(dial!=null)for(int s=0;s<dial.length;s++)for(int m=0;dial[s]!=null && m<3;m++)all.add(dial[s][m]);
            for(int i=0;i<fade.length;i++)all.add(fade[i]);
            return all;
        }
        /** Draw order: stock car picture, cockpit, preview, our fade, then the stock tree above (title bar, gradient (hidden while shown), list). */
        void insert() {
            Widget parent=car.getParent();ArrayList layers=layers();
            for(int i=0;i<layers.size();i++) {
                Widget w=(Widget)layers.get(i);
                parent.add(w);
                ArrayList children=parent.getChildren();
                int at=children.indexOf(car);
                if(at<0 || !children.remove(w))throw new IllegalStateException("cockpit order");
                children.add(at+1+i,w);
            }
        }
        void detach() {
            ArrayList layers=layers();
            for(int i=0;i<layers.size();i++) {
                Widget w=(Widget)layers.get(i);
                try {if(w.getParent()!=null)w.getParent().remove(w);}catch(Throwable ignored){}
            }
        }
        /** Shows the cockpit for a known car type; otherwise the stock picture stays. */
        void show() {
            if(shown)return;
            reload();
            int t;
            try {t=picture.getBitmapIdx();}catch(Throwable unknown){t=-1;}
            if(t<0 || t>=types)return;
            type=t;carVisible=car.isVisible();
            picture.setVisible(true);for(int i=0;i<fade.length;i++)fade[i].setVisible(true);
            car.setVisible(false);
            if(carFade!=null){carFadeVisible=carFade.isVisible();carFade.setVisible(false);}
            shown=true;
        }
        /** Previews whose file the stock screen cleanup had dropped at the last show. */
        int reloaded;
        /**
         * 0.8.0-rc3: leaving the CAR screen runs the stock cleanup over its
         * tree, and Image.cleanup drops the image's resource locator. The
         * HMI may bring the same screen object back (screen cache) without
         * decorating it again: the cockpit (bitmap ids) loads again at its
         * next paint, but a preview set by URI only in previews() stayed
         * empty from then on (US MU1476 rc2: preview gone on a later open).
         * Setting the same URI again is a no-op in stock setResourceLocator
         * (it compares the locator), so this only repairs a cleared preview.
         */
        void reload() {
            if(dial==null)return;
            int n=0;
            for(int s=0;s<dial.length;s++)for(int m=0;dial[s]!=null && m<3;m++) {
                Image i=dial[s][m];
                if(i.getResourceLocator()==null)n++;
                i.setResourceLocatorToURI(path(s,m));
            }
            reloaded=n;
        }
        static String path(int s,int m){return artDir+"/pcm4ac-page-dial-"+s+"-"+m+".png";}
        /** For the OPEN health line. */
        String state() {
            return "cockpit "+(shown?"type "+type:"not shown")+", previews "+(dial==null?"none":"reloaded "+reloaded)
                +", stock car "+(car.isVisible()?"visible":"hidden");
        }
        /** The preview: only with the cockpit shown, a known profile and the cluster display on. */
        void preview(int p) {
            if(dial==null)return;
            int mask=-1,mode=-1;
            if(shown && p>=0 && (p&256)!=0){mask=mask(type);mode=Panel.choice(p);}
            for(int s=0;s<dial.length;s++)for(int m=0;dial[s]!=null && m<3;m++)dial[s][m].setVisible(s==mask && m==mode);
        }
        /** Everything of ours hidden and the stock car picture as it was. */
        void restore() {
            ArrayList layers=layers();
            for(int i=0;i<layers.size();i++)((Widget)layers.get(i)).setVisible(false);
            if(shown){car.setVisible(carVisible);if(carFade!=null)carFade.setVisible(carFadeVisible);shown=false;}
        }
    }

    /**
     * A21 wireless switches. The HMI cannot be assumed to write /mnt/persist:
     * it shows /tmp/pcm4-flags-state (written by the root keeper in
     * pcm4ac-iap2-align.sh, all keys, the truth) and asks for changes through
     * /tmp/pcm4-flags-request ("key=0|1" lines). The keeper applies a request
     * within about 10 s, deletes it and rewrites the state. Until then, or for
     * PENDING_MS at most, a switch shows the value just requested.
     */
    static final class Flags {
        /* zoom (r3): the cluster's manual map zoom zooms CarPlay on the cluster
         * (ClusterZoom reads the same state file); applies at the next zoom.
         * tbt (r4): iPhone route guidance on the cluster's navigation page
         * (ClusterTbt reads the same state file); applies within seconds.
         * aggr (0.8.4): Wi-Fi video bundling; applies at the next hotspot start.
         * early (0.8.5): CarPlay before navigation; applies at the next PCM start.
         * spatial: spatial audio (5.1); applies at the next CarPlay session. */
        static final String[] KEYS={"vehicle","eap","motion","zoom","tbt","aggr","early","spatial"};
        static final boolean[] DEFAULTS={true,false,true,true,true,false,false,false};
        static final long PENDING_MS=15000L;
        static String statePath="/tmp/pcm4-flags-state",requestPath="/tmp/pcm4-flags-request";
        private final boolean[] pending=new boolean[KEYS.length],requested=new boolean[KEYS.length];
        private final long[] requestedAt=new long[KEYS.length];
        /* Choices (seconds, popup order), pending like a switch:
         * 0.7.9 wait=15|10|5|1 (wireless start wait; default 1 from 0.8.5-rc2,
         * 15 before); 0.7.18 navwait=20|10|5|3 (navigation start wait, default 20). */
        static final String[] CHOICE_KEYS={"wait","navwait"};
        static final int[][] CHOICES={{15,10,5,1},{20,10,5,3}};
        static final int[] CHOICE_DEFAULTS={1,20};
        static final int[] WAITS=CHOICES[0],NAV_WAITS=CHOICES[1];
        private final int[] choicePending={CHOICE_DEFAULTS[0],CHOICE_DEFAULTS[1]};
        private final boolean[] choiceRequested=new boolean[CHOICES.length];
        private final long[] choiceAt=new long[CHOICES.length];

        /** The last wait=15|10|5|1 line; 1 without one. */
        static int parseWait(String text){return parseChoice(text,0);}
        /** The last valid KEY=value line of choice c; its default without one. */
        static int parseChoice(String text,int c) {
            int[] values=CHOICES[c];int value=CHOICE_DEFAULTS[c];
            if(text==null)return value;
            String key=CHOICE_KEYS[c]+"=";
            int start=0;
            while(start<text.length()) {
                int end=text.indexOf('\n',start);if(end<0)end=text.length();
                String line=text.substring(start,end).trim();start=end+1;
                if(!line.startsWith(key))continue;
                String v=line.substring(key.length()).trim();
                for(int i=0;i<values.length;i++)if(String.valueOf(values[i]).equals(v))value=values[i];
            }
            return value;
        }
        /** The wait the row shows now. */
        synchronized int currentWait(long now){return currentChoice(0,now);}
        /** The value of choice c the row shows now. */
        synchronized int currentChoice(int c,long now) {
            int value=parseChoice(readState(),c);
            if(!choiceRequested[c])return value;
            boolean waiting=new File(requestPath).exists();
            if(value==choicePending[c] && !waiting)choiceRequested[c]=false;
            else if(waiting || (now>=choiceAt[c] && now-choiceAt[c]<PENDING_MS))return choicePending[c];
            else choiceRequested[c]=false;
            return value;
        }
        /** Queues wait=seconds with any switch still pending. */
        synchronized boolean requestWait(int seconds,long now){return requestChoice(0,seconds,now);}
        /** Queues choice c = seconds with any switch or choice still pending. */
        synchronized boolean requestChoice(int c,int seconds,long now) {
            boolean was=choiceRequested[c];int old=choicePending[c];long oldAt=choiceAt[c];
            choicePending[c]=seconds;choiceRequested[c]=true;choiceAt[c]=now;
            if(writeRequest())return true;
            choiceRequested[c]=was;choicePending[c]=old;choiceAt[c]=oldAt;return false;
        }
        private boolean writeRequest() {
            StringBuffer b=new StringBuffer();
            for(int k=0;k<KEYS.length;k++)if(requested[k])b.append(KEYS[k]).append('=').append(pending[k]?'1':'0').append('\n');
            for(int c=0;c<CHOICES.length;c++)if(choiceRequested[c])b.append(CHOICE_KEYS[c]).append('=').append(choicePending[c]).append('\n');
            try {replace(requestPath,b.toString());return true;}
            catch(IOException failed){return false;}
        }

        /** key=0|1 lines; anything else is ignored; a missing key keeps its default. */
        static boolean[] parse(String text) {
            boolean[] on=new boolean[KEYS.length];
            for(int i=0;i<KEYS.length;i++)on[i]=DEFAULTS[i];
            if(text==null)return on;
            int start=0;
            while(start<text.length()) {
                int end=text.indexOf('\n',start);if(end<0)end=text.length();
                String line=text.substring(start,end).trim();start=end+1;
                int eq=line.indexOf('=');if(eq<=0)continue;
                String key=line.substring(0,eq).trim(),value=line.substring(eq+1).trim();
                for(int i=0;i<KEYS.length;i++)if(KEYS[i].equals(key)) {
                    if("1".equals(value))on[i]=true;else if("0".equals(value))on[i]=false;
                }
            }
            return on;
        }
        /** True with a spatialok=1 line: the keeper takes spatial=1 on this firmware. */
        static boolean spatialAvailable(String text) {
            if(text==null)return false;
            int start=0;
            while(start<text.length()) {
                int end=text.indexOf('\n',start);if(end<0)end=text.length();
                if(text.substring(start,end).trim().equals("spatialok=1"))return true;
                start=end+1;
            }
            return false;
        }
        static String readState() {
            try {return Pcm4acSettings.read(statePath,256);}catch(IOException absent){return null;}
        }
        /** What the switches show now. */
        synchronized boolean[] current(long now) {
            boolean[] on=parse(readState());
            boolean waiting=new File(requestPath).exists();
            for(int i=0;i<KEYS.length;i++) {
                if(!requested[i])continue;
                if(on[i]==pending[i] && !waiting)requested[i]=false;            // applied
                else if(waiting || (now>=requestedAt[i] && now-requestedAt[i]<PENDING_MS))on[i]=pending[i];
                else requested[i]=false;                                        // not applied: show the truth
            }
            return on;
        }
        /** Queues key i = on (with any other key still pending). False if the request could not be written. */
        synchronized boolean request(int i,boolean on,long now) {
            pending[i]=on;requested[i]=true;requestedAt[i]=now;
            if(writeRequest())return true;
            requested[i]=false;return false;
        }
        /** Write .new, then rename; File.renameTo has failed on the unit (A18), so fall back to one in-place write. */
        static void replace(String path,String value) throws IOException {
            File tmp=new File(path+".new"),out=new File(path);
            Pcm4acSettings.write(tmp.getPath(),value);
            if(tmp.renameTo(out))return;
            out.delete();
            if(tmp.renameTo(out))return;
            tmp.delete();
            Pcm4acSettings.write(path,value);
        }
    }
}
