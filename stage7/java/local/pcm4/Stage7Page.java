package local.pcm4;

import java.io.*;
import java.util.ArrayList;
import com.elektrobit.hmi.widgets.core.*;
import com.elektrobit.hmi.widgets.core.renderer.*;
import de.audi.atip.hmi.view.Screen;
import de.audi.atip.hmi.event.KeyEvent;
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
        Panel panel=new Panel(stock,find(root,"screenTitleLabel"));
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
    static final class Panel extends ListMenu {
        final ListMenu stock;final Label title;final Row[] rows=new Row[7];
        String stockTitle;boolean open;
        Panel(ListMenu stock,Widget title) {
            super(stock.getX(),stock.getY(),stock.getWidth(),stock.getHeight());
            this.stock=stock;this.title=title instanceof Label?(Label)title:null;
            setWidgetName(MARKER);setElementsPerPage(3);setRestoreFocusOnReEntry(true);
            setDDSFocusPriority(stock.getDDSFocusPriority()+1);
            ListMenuRenderer renderer=new ListMenuRenderer(this);setRenderer(renderer);
            renderer.setBitmapIds(new int[]{85,850,420,421});
            renderer.setBitmapWidths(new int[]{800,1,1,1});renderer.setBitmapHeights(new int[]{2,1,9,9});
            for(int i=0;i<rows.length;i++){rows[i]=new Row(this,i,"");add(rows[i]);}
            refresh();setVisible(false);
        }
        void refresh() {
            int p=Stage6Settings.currentProfile();boolean known=p>=0;
            rows[0].text.setText(known?((p&256)!=0?"[x] ":"[ ] ")+"Cluster CarPlay override":"[?] Cluster override: load settings");
            rows[1].text.setText("Mode: "+(!known?"unknown":(p&3)==1?"Map only":(p&3)==2?"Instructions only":"Map + instructions"));
            rows[2].text.setText("Speed limit: "+policy(p,2));rows[3].text.setText("ETA: "+policy(p,4));
            rows[4].text.setText("Load / migrate current settings");
            rows[5].text.setText("Refresh: "+Stage6Settings.currentResult());rows[6].text.setText("Back to Car settings");
            setInvalid(true);
        }
        static String policy(int p,int shift) {int v=(p>>shift)&3;return p<0?"unknown":v==1?"On":v==2?"Off":"Phone default";}
        void show() {
            if(open)return;
            refresh();stockTitle=title==null?null:title.getText();
            stock.setVisible(false);setVisible(true);open=true;
            if(title!=null)title.setText("CarPlay settings");
            stock.looseFocus();requestDDSFocus(this,getDDSFocusPriority());resetScrollPos();
            health("OPEN CarPlay page");
        }
        void close(boolean focus) {
            if(!open)return;
            open=false;setVisible(false);stock.setVisible(true);
            if(title!=null && stockTitle!=null)title.setText(stockTitle);
            if(focus){dropDDSFocus(this);requestDDSFocus(stock,stock.getDDSFocusPriority());}
            health("CLOSED CarPlay page");
        }
        void selected(int index) {
            if(index==-1){show();return;}if(index==6){close(true);return;}
            if(index==5){refresh();return;}
            int p=Stage6Settings.currentProfile();String action;
            if(index==4)action="migrate";
            else if(p<0){refresh();rows[5].text.setText("Load settings first; no change saved");return;}
            else if(index==0)action=(p&256)==0?"override-on":"override-off";
            else if(index==1)action=(p&3)==0?"cluster-map":(p&3)==1?"cluster-instruction":"cluster-card";
            else if(index==2)action=(p&12)==4?"cluster-speed-off":"cluster-speed-on";
            else action=(p&48)==16?"cluster-eta-off":"cluster-eta-on";
            boolean accepted=Stage6Settings.selectFromUi(action);refresh();
            rows[5].text.setText(accepted?"Saving; select Refresh to confirm":"Worker unavailable/busy; select Refresh");
            health(accepted?"QUEUED "+action:"NOT QUEUED "+action);
        }
    }
    static final class Row extends Button {
        final Panel panel;final int index;final Label text;
        Row(Panel panel,int index,String label) {
            super(0,0,478,120);this.panel=panel;this.index=index;
            setWidgetName("pcm4-stage7-row-"+index);setLongPressTime(0);
            setRenderer(new GroupButtonRenderer(this));
            // OEM Label.setText calls renderer.update immediately, even before
            // screen initialization. Install the renderer/fonts before text.
            text=new Label(0,0,438,48);
            LabelRenderer renderer=new LabelRenderer(text);renderer.setFonts(FontFactory.getFonts(1));text.setRenderer(renderer);
            text.setText(label);text.setYBaseline(39);
            add(text);
        }
        public void fireEvent() {
            try {panel.selected(index);}catch(Throwable failure){health("ERROR action "+failure.getClass().getName());}
        }
    }
}
