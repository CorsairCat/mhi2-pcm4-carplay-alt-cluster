"""Minimal widgets for testing page logic, not a model of the OEM renderer."""
from pathlib import Path
import sys
out=Path(sys.argv[1])
sources={
'de/audi/atip/base/IFrameworkAccess.java': 'public interface IFrameworkAccess {de.audi.atip.i18n.ILanguageManager getLanguageMgr();}',
'de/audi/atip/i18n/ILanguageManager.java': 'public interface ILanguageManager {Language getCurrentLanguage(String component);}',
'de/audi/atip/i18n/Language.java': 'public class Language {private final java.util.Locale locale; public Language(java.util.Locale locale){this.locale=locale;} public java.util.Locale getLocale(){return locale;}}',
'de/audi/atip/hmi/view/Screen.java': 'public interface Screen {}',
'com/elektrobit/hmi/widgets/manager/FontWrapper.java': 'public class FontWrapper {}',
'de/audi/tghu/system/hmi/porschehigh/FontFactory.java': 'public final class FontFactory {public static com.elektrobit.hmi.widgets.manager.FontWrapper[] getFonts(int n){return new com.elektrobit.hmi.widgets.manager.FontWrapper[0];}}',
'de/audi/atip/hmi/event/KeyEvent.java': 'public class KeyEvent {int key;public boolean consumed;public KeyEvent(int k){key=k;}public int getKeyCode(){return key;}public void consume(){consumed=true;}public boolean isConsumed(){return consumed;}}',
'com/elektrobit/hmi/widgets/core/Widget.java': '''
import java.util.ArrayList;
import com.elektrobit.hmi.widgets.core.renderer.WidgetRenderer;
public class Widget {
 public static de.audi.atip.hmi.HMIService hmiService;
 public static de.audi.atip.base.IFrameworkAccess framework;
 public static Widget focus;public static String failName;String name;Widget parent;ArrayList children=new ArrayList();
 int x,y,w,h,priority;boolean visible=true,inited;WidgetRenderer renderer;
 public Widget(){this(0,0,800,480);}public Widget(int x,int y,int w,int h){this.x=x;this.y=y;this.w=w;this.h=h;}
 public void add(Widget c){if(failName!=null&&failName.equals(c.name))throw new IllegalStateException("fixture add failure");children.add(c);c.parent=this;}
 public void remove(Widget c){children.remove(c);c.parent=null;}
 public Widget getParent(){return parent;}public ArrayList getChildren(){return children;}
 public void setWidgetName(String s){name=s;}public String getWidgetName(){return name;}
 public boolean isInited(){return inited;}public void setInited(boolean v){inited=v;}
 public void setVisible(boolean b){visible=b;}public boolean isVisible(){return visible;}
 public void setRenderer(WidgetRenderer r){renderer=r;}public WidgetRenderer getRenderer(){return renderer;}public void setEnabled(boolean b){}public void setInvalid(boolean b){}
 public int getX(){return x;}public int getY(){return y;}public void setY(int value){y=value;}public int getWidth(){return w;}public int getHeight(){return h;}
 public void setDDSFocusPriority(int p){priority=p;}public int getDDSFocusPriority(){return priority;}
 protected void requestDDSFocus(Widget target,int p){focus=target;}protected void dropDDSFocus(Widget target){if(focus==target)focus=null;}
}''',
'com/elektrobit/hmi/widgets/core/ScreenWidget.java': 'public class ScreenWidget extends Widget implements de.audi.atip.hmi.view.Screen {public ScreenWidget(){super();}}',
'com/elektrobit/hmi/widgets/core/Label.java': 'public class Label extends Widget {String text="";public Label(int x,int y,int w,int h){super(x,y,w,h);}public void setText(String s){if(text!=s && renderer==null)throw new NullPointerException("OEM Label.setText requires renderer");text=s;}public String getText(){return text;}public void setYBaseline(int n){}public void setButtonType(int n){}public void setTouchAreaMode(int n){}}',
'com/elektrobit/hmi/widgets/core/Button.java': 'public class Button extends Widget {public static final int CHOICE_VALUE_CHECKT=1,CHOICE_VALUE_UNCHECKT=0,FLAG_CHOICE_VALUE_CHANGED=512;protected int modelValue;public boolean isChecked(){return modelValue==1;}public Button(int x,int y,int w,int h){super(x,y,w,h);}public void setLongPressTime(int n){}public void fireEvent(){}}',
'com/elektrobit/hmi/widgets/core/HGroup.java': 'public class HGroup extends Widget {public HGroup(int x,int y,int w,int h){super(x,y,w,h);}public void setItemSpacing(int[] n){}}',
'com/elektrobit/hmi/widgets/core/renderer/HGroupRenderer.java': 'public class HGroupRenderer extends WidgetRenderer {public HGroupRenderer(com.elektrobit.hmi.widgets.core.Widget w){}}',
'com/elektrobit/hmi/widgets/core/VGroup.java': 'public class VGroup extends Widget {public VGroup(int x,int y,int w,int h){super(x,y,w,h);}public void setItemSpacing(int[] n){}}',
'com/elektrobit/hmi/widgets/core/renderer/VGroupRenderer.java': 'public class VGroupRenderer extends WidgetRenderer {public VGroupRenderer(com.elektrobit.hmi.widgets.core.Widget w){}}',
'com/elektrobit/hmi/widgets/core/ListMenu.java': '''
public class ListMenu extends Widget {
 public ListMenu(int x,int y,int w,int h){super(x,y,w,h);}
 public void setElementsPerPage(int n){}
 public void setRestoreFocusOnReEntry(boolean b){}
 public boolean looseFocus(){if(focus==this)focus=null;return true;}
 public void resetScrollPos(){if(!children.isEmpty())((Widget)children.get(0)).setY(0);}
 public void alignToTop(){
  int top=0;
  for(int i=0;i<children.size();i++){Widget row=(Widget)children.get(i);row.setY(top);top+=row.getHeight();}
 }
 public void updateItemPositions(boolean redraw,int offset,boolean updateCursor,int trend){}
}''',
'com/elektrobit/hmi/widgets/core/renderer/WidgetRenderer.java': 'public class WidgetRenderer {public void update(int flags){}}',
'com/elektrobit/hmi/widgets/core/renderer/CheckBoxRenderer.java': 'public class CheckBoxRenderer extends WidgetRenderer {public int[] ids;public CheckBoxRenderer(com.elektrobit.hmi.widgets.core.Widget w){}public void setBitmapIds(int[] v){ids=v;}public void setBitmapWidths(int[] v){}public void setBitmapHeights(int[] v){}}',
'de/audi/atip/hmi/HMIService.java': 'public interface HMIService {de.audi.atip.hmi.event.EventDispatcher getEventDispatcher();}',
'de/esolutions/fw/util/commons/job/Job.java': 'public class Job {}',
'de/audi/atip/hmi/event/EventDispatcher.java': 'public interface EventDispatcher {de.esolutions.fw.util.commons.job.Job postEvent(ATIPEvent e);}',
'de/audi/atip/hmi/event/ATIPEvent.java': 'public class ATIPEvent {public void dispatch(){}}',
'de/audi/atip/hmi/event/RunnableEvent.java': 'public class RunnableEvent extends ATIPEvent {Runnable run;public RunnableEvent(Runnable r){run=r;}public void dispatch(){run.run();}}',
'com/elektrobit/hmi/widgets/core/renderer/ListMenuRenderer.java': 'public class ListMenuRenderer extends WidgetRenderer {public ListMenuRenderer(com.elektrobit.hmi.widgets.core.Widget w){}public void setBitmapIds(int[] v){}public void setBitmapWidths(int[] v){}public void setBitmapHeights(int[] v){}}',
'com/elektrobit/hmi/widgets/core/renderer/GroupButtonRenderer.java': 'public class GroupButtonRenderer extends WidgetRenderer {public GroupButtonRenderer(com.elektrobit.hmi.widgets.core.Widget w){}}',
'com/elektrobit/hmi/widgets/core/renderer/LabelRenderer.java': 'public class LabelRenderer extends WidgetRenderer {public LabelRenderer(com.elektrobit.hmi.widgets.core.Widget w){}public void setFonts(com.elektrobit.hmi.widgets.manager.FontWrapper[] fonts){}}'
}
for name,body in sources.items():
 p=out/name;p.parent.mkdir(parents=True,exist_ok=True)
 p.write_text('package '+str(Path(name).parent).replace('/','.')+';\n'+body+'\n')
