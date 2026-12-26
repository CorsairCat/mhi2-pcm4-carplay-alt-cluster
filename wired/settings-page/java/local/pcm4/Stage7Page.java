package local.pcm4;

import java.io.*;
import java.util.ArrayList;
import java.util.Locale;
import de.audi.atip.i18n.ILanguageManager;
import de.audi.atip.i18n.Language;
import com.elektrobit.hmi.widgets.core.*;
import com.elektrobit.hmi.widgets.core.renderer.*;
import de.audi.atip.hmi.view.Screen;
import de.audi.atip.hmi.event.KeyEvent;
import de.audi.atip.hmi.event.RunnableEvent;
import de.audi.tghu.system.hmi.porschehigh.FontFactory;

/** A local subpage in the stock CAR screen. No global event/model IDs. */
public final class Stage7Page {
    private static final String MARKER="pcm4-stage7-panel";
    private Stage7Page() { }
    private static String mode() {
        try {return Stage6Settings.read("/mnt/app/root/pcm4-projection/stage7-page-enabled",16);}
        catch(IOException missing){return "";}
    }
    private static void health(String value) {
        try {Stage6Settings.write("/tmp/pcm4-stage7-health","PCM4PAGE1\n"+value+"\nEND1\n");}
        catch(IOException ignored) { }
    }
    static Widget find(Widget root,String name) {
        ArrayList pending=new ArrayList();pending.add(root);int visited=0;
        while(!pending.isEmpty() && visited++<256) {
            Widget w=(Widget)pending.remove(pending.size()-1);
            if(name.equals(w.getWidgetName()))return w;
            ArrayList children=w.getChildren();
            if(children!=null)for(int i=0;i<children.size() && pending.size()<256;i++)pending.add(children.get(i));
        }
        return null;
    }
    public static Screen decorate(Screen original) {
        try {return decorate(original,mode());}
        catch(Throwable failure){health("ERROR "+failure.getClass().getName());return original;}
    }
    static Screen decorate(Screen original,String mode) throws Throwable {
        if(!"test\n".equals(mode) && !"add\n".equals(mode))return original;
        if(!(original instanceof ScreenWidget)) {health("ERROR unsupported screen type");return original;}
        ScreenWidget root=(ScreenWidget)original;
        if(root.isInited() || find(root,MARKER)!=null)return original;
        Widget candidate=find(root,"listMenu");
        if(!(candidate instanceof ListMenu) || candidate.getParent()==null){health("ERROR stock list absent");return original;}
        ListMenu stock=(ListMenu)candidate;
        Panel panel=new Panel(stock,find(root,"screenTitleLabel"),find(root,"carImage"));
        Entry entry=new Entry(panel);
        if("test\n".equals(mode)) {
            health("PASS construction-only; controls=4; stock tree unchanged; no DB writes");return original;
        }
        Widget parent=stock.getParent();
        try {parent.add(panel);stock.add(entry);}
        catch(Throwable failure) {
            try {if(entry.getParent()!=null)stock.remove(entry);}catch(Throwable ignored){}
            try {if(panel.getParent()!=null)parent.remove(panel);}catch(Throwable ignored){}
            throw failure;
        }
        health("PASS CarPlay entry attached; native display/focus/back need vehicle test");return original;
    }
    public static boolean back(ScreenWidget root,KeyEvent event,boolean release) {
        try {
            if(event.isConsumed())return false;
            int code=event.getKeyCode();if(code!=15 && code!=41)return false;
            Widget found=find(root,MARKER);
            if(!(found instanceof Panel) || !((Panel)found).open)return false;
            if(release)((Panel)found).close(true);
            event.consume();return true;
        }catch(Throwable failure){health("ERROR back "+failure.getClass().getName());return false;}
    }
    public static void leaving(ScreenWidget root) {
        try {Widget found=find(root,MARKER);if(found instanceof Panel)((Panel)found).close(false);}
        catch(Throwable failure){health("ERROR leave "+failure.getClass().getName());}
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

    static final class Text {
        // English message key, German, French, Italian, Spanish, Russian.
        private static final String[][] EUROPEAN={
            {"CarPlay settings","CarPlay-Einstellungen","Réglages CarPlay","Impostazioni CarPlay","Ajustes de CarPlay","Настройки CarPlay"},
            {"Cluster CarPlay override","CarPlay im Kombiinstrument","CarPlay au combiné","CarPlay nel quadro strumenti","CarPlay en el cuadro de instrumentos","CarPlay на приборной панели"},
            {"Mode: ","Modus: ","Mode : ","Modalità: ","Modo: ","Режим: "},
            {"unknown","unbekannt","inconnu","sconosciuta","desconocido","неизвестно"},
            {"Map only","Nur Karte","Carte seule","Solo mappa","Solo mapa","Только карта"},
            {"Instructions only","Nur Navigationshinweise","Guidage seul","Solo indicazioni","Solo indicaciones","Только подсказки"},
            {"Map + instructions","Karte und Navigationshinweise","Carte et guidage","Mappa e indicazioni","Mapa e indicaciones","Карта и подсказки"},
            {"Speed limit","Tempolimit","Limitation de vitesse","Limite di velocità","Límite de velocidad","Ограничение скорости"},
            {"Arrival info (ETA)","Voraussichtliche Ankunft","Heure d’arrivée estimée","Arrivo previsto","Hora estimada de llegada","Время прибытия (ETA)"},
            {"Back to vehicle settings","Zurück zu den Fahrzeugeinstellungen","Retour aux réglages du véhicule","Torna alle impostazioni del veicolo","Volver a los ajustes del vehículo","Назад к настройкам авто"},
            {" - unavailable"," – nicht verfügbar"," – indisponible"," – non disponibile"," – no disponible"," – недоступно"},
            {" (phone default)"," (Telefoneinstellung)"," (selon le téléphone)"," (come sul telefono)"," (según el teléfono)"," (как на телефоне)"},
            {"Database not loaded","Einstellungen nicht geladen","Réglages non chargés","Impostazioni non caricate","Ajustes sin cargar","Настройки не загружены"},
            {"Settings loaded","Einstellungen geladen","Réglages chargés","Impostazioni caricate","Ajustes cargados","Настройки загружены"},
            {"Saving settings...","Einstellungen werden gespeichert…","Enregistrement des réglages…","Salvataggio impostazioni…","Guardando ajustes…","Сохранение…"},
            {"Settings saved","Einstellungen gespeichert","Réglages enregistrés","Impostazioni salvate","Ajustes guardados","Настройки сохранены"},
            {"Saved ON - reconnect CarPlay to apply","Aktiviert. CarPlay neu verbinden.","Activé. Reconnectez CarPlay.","Attivato. Ricollega CarPlay.","Activado. Vuelve a conectar CarPlay.","Включено. Переподключите CarPlay."},
            {"Saved OFF - reconnect CarPlay to apply","Deaktiviert. CarPlay neu verbinden.","Désactivé. Reconnectez CarPlay.","Disattivato. Ricollega CarPlay.","Desactivado. Vuelve a conectar CarPlay.","Выключено. Переподключите CarPlay."},
            {"Unable to save settings","Speichern fehlgeschlagen","Échec de l’enregistrement","Salvataggio non riuscito","No se pudieron guardar los ajustes","Не удалось сохранить"},
            {"Settings unavailable - try again","Einstellungen nicht verfügbar. Erneut versuchen.","Réglages indisponibles. Réessayez.","Impostazioni non disponibili. Riprova.","Ajustes no disponibles. Inténtalo de nuevo.","Недоступно. Повторите попытку."}
        };
        final boolean chinese,traditional;
        private final int european;
        Text(Locale locale) {
            String language=locale.getLanguage();
            chinese="zh".equals(language);
            String country=locale.getCountry();
            traditional="TW".equals(country)||"HK".equals(country)||"MO".equals(country);
            european="de".equals(language)?1:"fr".equals(language)?2:
                "it".equals(language)?3:"es".equals(language)?4:"ru".equals(language)?5:0;
        }
        String label(String en,String cn,String tw) {
            if(chinese)return traditional?tw:cn;
            if(european!=0)for(int i=0;i<EUROPEAN.length;i++){
                if(en.equals(EUROPEAN[i][0]))return EUROPEAN[i][european];
            }
            return en;
        }
        String title() {return label("CarPlay settings","CarPlay 设置","CarPlay 設定");}
        String result(String english) {
            if("Database not loaded".equals(english))return label(english,"尚未加载设置","尚未載入設定");
            if("Settings loaded".equals(english))return label(english,"设置已加载","設定已載入");
            if("Saving settings...".equals(english))return label(english,"正在保存…","正在儲存…");
            if("Settings saved".equals(english))return label(english,"设置已保存","設定已儲存");
            if("Saved ON - reconnect CarPlay to apply".equals(english))
                return label(english,"已开启，请重新连接 CarPlay","已開啟，請重新連接 CarPlay");
            if("Saved OFF - reconnect CarPlay to apply".equals(english))
                return label(english,"已关闭，请重新连接 CarPlay","已關閉，請重新連接 CarPlay");
            if(english.startsWith("ERROR ") && (chinese || european!=0))
                return label("Unable to save settings","无法保存设置","無法儲存設定");
            return english;
        }
    }

    static final class Entry extends Button {
        final Panel panel;
        Entry(Panel panel) {
            super(0,0,478,120);
            this.panel=panel;
            setWidgetName("pcm4-stage7-row--1");setLongPressTime(0);
            setRenderer(new GroupButtonRenderer(this));
            // Match the stock CAR landing list: Button > VGroup > HGroup > label.
            VGroup column=new VGroup(0,0,478,120);
            column.setRenderer(new VGroupRenderer(column));
            column.setItemSpacing(new int[]{0,0});
            HGroup line=new HGroup(0,0,478,52);
            line.setRenderer(new HGroupRenderer(line));
            line.setItemSpacing(new int[]{20,0});
            Label heading=new Label(0,0,438,48);
            LabelRenderer renderer=new LabelRenderer(heading);
            renderer.setFonts(FontFactory.getFonts(1));heading.setRenderer(renderer);
            heading.setButtonType(1);heading.setTouchAreaMode(1);heading.setYBaseline(39);
            heading.setText(panel.labels.title());
            line.add(heading);column.add(line);add(column);
        }
        public void fireEvent(){
            try {panel.show();}
            catch(Throwable failure){health("ERROR action "+failure.getClass().getName());}
        }
    }
    static final class Panel extends ListMenu implements Stage6Settings.UiListener {
        final ListMenu stock;final Label title;final Widget carImage;final Row[] rows=new Row[6];final Text labels=new Text(displayLocale());
        String stockTitle;boolean open,stockVisible,imageVisible;
        private boolean refreshQueued;
        Panel(ListMenu stock,Widget title,Widget carImage) {
            // Stock full-width settings use 22px margins; the CAR landing list
            // is only 481px wide because it shares space with the vehicle image.
            super(22,stock.getY(),756,stock.getHeight());
            this.stock=stock;this.title=title instanceof Label?(Label)title:null;this.carImage=carImage;
            setWidgetName(MARKER);setElementsPerPage(5);setRestoreFocusOnReEntry(true);
            setDDSFocusPriority(stock.getDDSFocusPriority()+1);
            ListMenuRenderer renderer=new ListMenuRenderer(this);setRenderer(renderer);
            renderer.setBitmapIds(new int[]{85,850,420,421});
            renderer.setBitmapWidths(new int[]{800,1,1,1});renderer.setBitmapHeights(new int[]{2,1,9,9});
            for(int i=0;i<rows.length;i++){rows[i]=new Row(this,i,"");add(rows[i]);}
            refresh();setVisible(false);
        }
        public void changed() {
            // The database worker never touches widgets. Reuse the stock HMI
            // dispatcher; at most one refresh event is retained for this page.
            synchronized(this){if(refreshQueued)return;refreshQueued=true;}
            try {
                if(Widget.hmiService==null)throw new IllegalStateException("HMI dispatcher unavailable");
                Widget.hmiService.getEventDispatcher().postEvent(new RunnableEvent(new Runnable(){public void run(){
                    synchronized(Panel.this){refreshQueued=false;}
                    if(open)refresh();
                }}));
            }catch(Throwable failure){synchronized(this){refreshQueued=false;}health("ERROR refresh "+failure.getClass().getName());}
        }
        void refresh() {
            int p=Stage6Settings.currentProfile();boolean known=p>=0,busy=Stage6Settings.uiBusy();
            rows[0].text.setText(labels.label("Cluster CarPlay override","仪表盘 CarPlay 显示","儀錶板 CarPlay 顯示"));rows[0].checked(known && (p&256)!=0);
            rows[1].text.setText(labels.label("Mode: ","模式：","模式：")+(!known?labels.label("unknown","未知","未知"):
                (p&3)==1?labels.label("Map only","仅地图","僅地圖"):
                (p&3)==2?labels.label("Instructions only","仅导航提示","僅導航提示"):
                labels.label("Map + instructions","地图和导航提示","地圖和導航提示")));
            rows[2].text.setText(labels.label("Speed limit","限速提示","速限提示")+policy(p,2));rows[2].checked(known && (p&12)==4);
            rows[3].text.setText(labels.label("Arrival info (ETA)","预计到达时间","預計抵達時間")+policy(p,4));rows[3].checked(known && (p&48)==16);
            rows[4].text.setText(labels.result(Stage6Settings.currentResult()));
            rows[5].text.setText(labels.label("Back to vehicle settings","返回车辆设置","返回車輛設定"));
            for(int i=0;i<4;i++)rows[i].setEnabled(known && !busy);
            setInvalid(true);
        }
        String policy(int p,int shift) {
            return p<0?labels.label(" - unavailable","（不可用）","（無法使用）"):
                ((p>>shift)&3)==0?labels.label(" (phone default)","（跟随手机）","（依手機設定）"):"";
        }
        void show() {
            if(open)return;
            refresh();stockTitle=title==null?null:title.getText();stockVisible=stock.isVisible();
            imageVisible=carImage!=null && carImage.isVisible();
            // The OEM scroll reset moves only the first item. Lay out the
            // entire list before showing it or handing focus back to it.
            resetScrollPos();
            alignToTop();
            updateItemPositions(true,0,true,-1);
            stock.setVisible(false);if(carImage!=null)carImage.setVisible(false);
            setVisible(true);open=true;Stage6Settings.observe(this);
            if(title!=null)title.setText(labels.title());
            stock.looseFocus();requestDDSFocus(this,getDDSFocusPriority());
            health("OPEN CarPlay page");
        }
        void close(boolean focus) {
            if(!open)return;
            open=false;Stage6Settings.unobserve(this);setVisible(false);stock.setVisible(stockVisible);
            if(carImage!=null)carImage.setVisible(imageVisible);
            if(title!=null && stockTitle!=null)title.setText(stockTitle);
            if(focus){dropDDSFocus(this);requestDDSFocus(stock,stock.getDDSFocusPriority());}
            health("CLOSED CarPlay page");
        }
        void selected(int index) {
            if(index==5){close(true);return;}
            int p=Stage6Settings.currentProfile();String action;
            if(index==4){if(p>=0){refresh();return;}action="migrate";}
            else if(p<0 || Stage6Settings.uiBusy()){refresh();return;}
            else if(index==0)action=(p&256)==0?"override-on":"override-off";
            else if(index==1)action=(p&3)==0?"cluster-map":(p&3)==1?"cluster-instruction":"cluster-card";
            else if(index==2)action=(p&12)==4?"cluster-speed-off":"cluster-speed-on";
            else action=(p&48)==16?"cluster-eta-off":"cluster-eta-on";
            boolean accepted=Stage6Settings.selectFromUi(action);refresh();
            if(!accepted)rows[4].text.setText(labels.label("Settings unavailable - try again","设置暂不可用，请重试","設定暫時無法使用，請重試"));
            health(accepted?"QUEUED "+action:"NOT QUEUED "+action);
        }
    }
    static final class Tick extends Button {
        final Panel panel;final int index;
        Tick(Panel panel,int index) {
            super(18,13,45,46);this.panel=panel;this.index=index;setLongPressTime(0);
            CheckBoxRenderer renderer=new CheckBoxRenderer(this);setRenderer(renderer);
            // Exact stock Porsche two-state checkbox assets, not text glyphs.
            renderer.setBitmapIds(new int[]{1083,1084,1603,1604});
            renderer.setBitmapWidths(new int[]{45,45,45,45});renderer.setBitmapHeights(new int[]{46,46,46,46});
        }
        void checked(boolean value) {
            int next=value?CHOICE_VALUE_CHECKT:CHOICE_VALUE_UNCHECKT;
            if(modelValue!=next){modelValue=next;getRenderer().update(FLAG_CHOICE_VALUE_CHANGED);setInvalid(true);}
        }
        public void fireEvent(){try{panel.selected(index);}catch(Throwable failure){health("ERROR action "+failure.getClass().getName());}}
    }
    static final class Row extends Button {
        final Panel panel;final int index;final Label text;final Tick tick;
        Row(Panel panel,int index,String label) {
            super(0,0,756,72);this.panel=panel;this.index=index;
            setWidgetName("pcm4-stage7-row-"+index);setLongPressTime(0);
            setRenderer(new GroupButtonRenderer(this));
            tick=index==0 || index==2 || index==3?new Tick(panel,index):null;
            int offset=tick==null?24:84;
            text=new Label(offset,0,getWidth()-offset-20,52);
            LabelRenderer renderer=new LabelRenderer(text);renderer.setFonts(FontFactory.getFonts(1));text.setRenderer(renderer);
            text.setText(label);text.setYBaseline(48);
            add(text);if(tick!=null)add(tick);
        }
        void checked(boolean value){if(tick!=null)tick.checked(value);}
        public void fireEvent() {
            try {panel.selected(index);}catch(Throwable failure){health("ERROR action "+failure.getClass().getName());}
        }
    }
}
