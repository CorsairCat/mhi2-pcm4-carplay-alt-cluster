package local.pcm4;

import java.io.*;
import java.util.ArrayList;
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
        Row entry=new Row(panel,-1,"CarPlay settings");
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
    static final class Panel extends ListMenu implements Stage6Settings.UiListener {
        final ListMenu stock;final Label title;final Widget carImage;final Row[] rows=new Row[6];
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
            rows[0].text.setText("Cluster CarPlay override");rows[0].checked(known && (p&256)!=0);
            rows[1].text.setText("Mode: "+(!known?"unknown":(p&3)==1?"Map only":(p&3)==2?"Instructions only":"Map + instructions"));
            rows[2].text.setText("Speed limit"+policy(p,2));rows[2].checked(known && (p&12)==4);
            rows[3].text.setText("Arrival info (ETA)"+policy(p,4));rows[3].checked(known && (p&48)==16);
            rows[4].text.setText(Stage6Settings.currentResult());rows[5].text.setText("Back to vehicle settings");
            for(int i=0;i<4;i++)rows[i].setEnabled(known && !busy);
            setInvalid(true);
        }
        static String policy(int p,int shift) {return p<0?" - unavailable":((p>>shift)&3)==0?" (phone default)":"";}
        void show() {
            if(open)return;
            refresh();stockTitle=title==null?null:title.getText();stockVisible=stock.isVisible();
            imageVisible=carImage!=null && carImage.isVisible();
            stock.setVisible(false);if(carImage!=null)carImage.setVisible(false);
            setVisible(true);open=true;Stage6Settings.observe(this);
            if(title!=null)title.setText("CarPlay settings");
            stock.looseFocus();requestDDSFocus(this,getDDSFocusPriority());resetScrollPos();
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
            if(index==-1){show();return;}if(index==5){close(true);return;}
            int p=Stage6Settings.currentProfile();String action;
            if(index==4){if(p>=0){refresh();return;}action="migrate";}
            else if(p<0 || Stage6Settings.uiBusy()){refresh();return;}
            else if(index==0)action=(p&256)==0?"override-on":"override-off";
            else if(index==1)action=(p&3)==0?"cluster-map":(p&3)==1?"cluster-instruction":"cluster-card";
            else if(index==2)action=(p&12)==4?"cluster-speed-off":"cluster-speed-on";
            else action=(p&48)==16?"cluster-eta-off":"cluster-eta-on";
            boolean accepted=Stage6Settings.selectFromUi(action);refresh();
            if(!accepted)rows[4].text.setText("Settings unavailable - try again");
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
            super(0,0,index==-1?478:756,index==-1?120:72);this.panel=panel;this.index=index;
            setWidgetName("pcm4-stage7-row-"+index);setLongPressTime(0);
            setRenderer(new GroupButtonRenderer(this));
            tick=index==0 || index==2 || index==3?new Tick(panel,index):null;
            int offset=tick==null?(index==-1?0:24):84;
            text=new Label(offset,0,getWidth()-offset-20,52);
            LabelRenderer renderer=new LabelRenderer(text);renderer.setFonts(FontFactory.getFonts(1));text.setRenderer(renderer);
            text.setText(label);text.setYBaseline(index==-1?39:48);
            add(text);if(tick!=null)add(tick);
        }
        void checked(boolean value){if(tick!=null)tick.checked(value);}
        public void fireEvent() {
            try {panel.selected(index);}catch(Throwable failure){health("ERROR action "+failure.getClass().getName());}
        }
    }
}
