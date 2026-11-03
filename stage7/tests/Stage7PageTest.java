package local.pcm4;
import java.lang.reflect.Field;
import com.elektrobit.hmi.widgets.core.*;
import de.audi.atip.hmi.event.KeyEvent;

/** Widget stubs exercise helper logic. Native layout/focus remain on-car tests. */
public final class Stage7PageTest {
    static void check(boolean good){if(!good)throw new AssertionError();}
    static ScreenWidget stock() {
        ScreenWidget root=new ScreenWidget();ListMenu list=new ListMenu(319,50,481,360);list.setWidgetName("listMenu");root.add(list);
        Label title=new Label(0,0,400,48);title.setWidgetName("screenTitleLabel");
        title.setRenderer(new com.elektrobit.hmi.widgets.core.renderer.LabelRenderer(title));
        title.setText("Car settings");root.add(title);
        for(int i=0;i<4;i++){Button row=new Button(0,0,478,120);row.setWidgetName("stock-row-"+i);list.add(row);}return root;
    }
    public static void main(String[] args)throws Throwable {
        try {new Label(0,0,1,1).setText("before renderer");throw new AssertionError("missing OEM renderer failure");}
        catch(NullPointerException expected) { }
        ScreenWidget root=stock();ListMenu list=(ListMenu)Stage7Page.find(root,"listMenu");
        check(Stage7Page.decorate(root,"off\n")==root&&list.getChildren().size()==4);
        check(Stage7Page.decorate(root,"test\n")==root&&list.getChildren().size()==4&&root.getChildren().size()==2);
        check(Stage7Page.decorate(root,"add\n")==root&&list.getChildren().size()==5&&root.getChildren().size()==3);
        Stage7Page.Panel panel=(Stage7Page.Panel)Stage7Page.find(root,"pcm4-stage7-panel");
        check(panel!=null&&!panel.isVisible());
        Stage7Page.decorate(root,"add\n");check(list.getChildren().size()==5&&root.getChildren().size()==3);
        Stage7Page.Row entry=(Stage7Page.Row)list.getChildren().get(4);entry.fireEvent();
        check(panel.open&&panel.isVisible()&&!list.isVisible()&&Widget.focus==panel);
        check(((Label)Stage7Page.find(root,"screenTitleLabel")).getText().equals("CarPlay settings"));
        Field profile=Stage6Settings.class.getDeclaredField("uiProfile");profile.setAccessible(true);
        for(int p=0;p<512;p++)if(Stage6Settings.valid(p)) {
            profile.setInt(null,p);panel.refresh();
            check(panel.rows[0].text.getText().startsWith((p&256)!=0?"[x]":"[ ]"));
            check(panel.rows[1].text.getText().contains((p&3)==1?"Map only":(p&3)==2?"Instructions only":"Map + instructions"));
        }
        profile.setInt(null,256);panel.rows[0].fireEvent();check(Stage6Settings.currentProfile()==256);
        check(panel.rows[5].text.getText().contains("unavailable/busy"));
        KeyEvent other=new KeyEvent(1);check(!Stage7Page.back(root,other,false)&&!other.consumed&&panel.open);
        KeyEvent popup=new KeyEvent(15);popup.consume();check(!Stage7Page.back(root,popup,true)&&panel.open);
        KeyEvent back=new KeyEvent(15);check(Stage7Page.back(root,back,false)&&back.consumed&&panel.open);
        check(Stage7Page.back(root,new KeyEvent(15),true)&&!panel.open&&list.isVisible()&&Widget.focus==list);
        check(((Label)Stage7Page.find(root,"screenTitleLabel")).getText().equals("Car settings"));
        check(!Stage7Page.back(root,new KeyEvent(15),true));
        entry.fireEvent();check(Stage7Page.back(root,new KeyEvent(41),true)&&!panel.open);
        entry.fireEvent();Stage7Page.leaving(root);check(!panel.open&&list.isVisible());
        ScreenWidget bad=stock();Widget.failName="pcm4-stage7-row--1";
        try {Stage7Page.decorate(bad,"add\n");throw new AssertionError();}catch(IllegalStateException expected){}finally{Widget.failName=null;}
        check(bad.getChildren().size()==2&&Stage7Page.find(bad,"pcm4-stage7-panel")==null);
        ScreenWidget live=stock();live.setInited(true);Stage7Page.decorate(live,"add\n");check(live.getChildren().size()==2);
        System.out.println("PASS: Stage7 construction-only isolation, duplicate prevention, attach rollback, four controls/all 216 profiles, unavailable DB honesty, local page focus, both Back keys, stock title and disconnect restoration (widget stubs; OEM rendering untested)");
    }
}
