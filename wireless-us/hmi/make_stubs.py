"""Minimal widgets for testing page logic, not a model of the OEM renderer."""
from pathlib import Path
import sys
out=Path(sys.argv[1])
sources={
'de/audi/atip/base/IFrameworkAccess.java': 'public interface IFrameworkAccess {de.audi.atip.i18n.ILanguageManager getLanguageMgr();de.audi.atip.start.ILastmodeHandler getLastmodeHandler();org.osgi.framework.BundleContext getBundleCxt();}',
'de/audi/atip/start/ILastmodeHandler.java': 'public interface ILastmodeHandler {int getLastmode(int t);int getLastmodeAudio(int t);void setLastmode(int t,int app,boolean persist);boolean isValidLastmode(int app);boolean isValidAudioLastmode(int app);}',
'de/audi/atip/i18n/ILanguageManager.java': 'public interface ILanguageManager {Language getCurrentLanguage(String component);}',
'de/audi/atip/i18n/Language.java': 'public class Language {private final java.util.Locale locale; public Language(java.util.Locale locale){this.locale=locale;} public java.util.Locale getLocale(){return locale;}}',
'de/audi/atip/hmi/view/Screen.java': 'public interface Screen {}',
'com/elektrobit/hmi/widgets/manager/FontWrapper.java': 'public class FontWrapper {}',
'com/elektrobit/hmi/widgets/manager/InitContext.java': 'public class InitContext {private final TerminalPorsche terminal;public InitContext(TerminalPorsche t){terminal=t;}public TerminalPorsche getTerminal(){return terminal;}}',
'de/audi/atip/hmi/event/WheelButtonEvent.java': 'public class WheelButtonEvent extends KeyEvent {public static final int RIGHTTURN=0,LEFTTURN=1;int direction,clicks;public WheelButtonEvent(int k,int d,int n){super(k);direction=d;clicks=n;}public int getDirection(){return direction;}public int getClickCount(){return clicks;}}',
'com/elektrobit/hmi/widgets/manager/TerminalPorsche.java': 'public class TerminalPorsche {public final StubFocus focus=new StubFocus();public de.audi.atip.hmi.IRootWindow window;public de.audi.tghu.hmi.porsche.IFocusManagerPorsche getFocusManager(){return focus;}public de.audi.atip.hmi.IRootWindow getRootWindow(){return window;}}',
'com/elektrobit/hmi/widgets/manager/StubFocus.java': 'public class StubFocus implements de.audi.tghu.hmi.porsche.IFocusManagerPorsche {public int redraws,delayed;public void redraw(boolean b){redraws++;}public void delayedRedraw(){delayed++;}}',
'de/audi/tghu/hmi/porsche/IFocusManagerPorsche.java': 'public interface IFocusManagerPorsche {void redraw(boolean b);void delayedRedraw();}',
'de/audi/atip/hmi/IRootWindow.java': 'public interface IRootWindow {}',
'de/audi/atip/hmi/AbstractWindow.java': 'public abstract class AbstractWindow implements IRootWindow {public int reposts;public void postRepaintEvent(){reposts++;}}',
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
 protected com.elektrobit.hmi.widgets.manager.InitContext initContext;
 /** Stub of the stock init: context, terminal, children (0.8.0 app framework: widgets added after the screen init). */
 public void init(com.elektrobit.hmi.widgets.manager.InitContext c){if(c==null)throw new NullPointerException("init without context");initContext=c;terminal=c.getTerminal();inited=true;for(int i=0;i<children.size();i++)((Widget)children.get(i)).init(c);}
 /** Stub only: the stock screen connection (ScreenWidget.connected: new InitContext, initChildren). */
 public void connectScreen(){connectTree();initContext=new com.elektrobit.hmi.widgets.manager.InitContext(terminal);for(int i=0;i<children.size();i++)((Widget)children.get(i)).init(initContext);}
 public boolean isInited(){return inited;}public void setInited(boolean v){inited=v;}
 public void setVisible(boolean b){visible=b;}public boolean isVisible(){return visible;}
 public void setRenderer(WidgetRenderer r){renderer=r;}public WidgetRenderer getRenderer(){return renderer;}public boolean enabled=true;public void setEnabled(boolean b){enabled=b;}public boolean isEnabled(){return enabled;}public void setInvalid(boolean b){}
 public int getX(){return x;}public int getY(){return y;}public void setX(int value){x=value;}public void setY(int value){y=value;}public int getWidth(){return w;}public int getHeight(){return h;}
 public void setHAlign(int n){}
 public void setH(int value){h=value;}
 com.elektrobit.hmi.widgets.manager.TerminalPorsche terminal;
 public com.elektrobit.hmi.widgets.manager.TerminalPorsche getTerminalImpl(){return terminal;}
 public void setTerminalImpl(com.elektrobit.hmi.widgets.manager.TerminalPorsche t){terminal=t;}
 /** As stock: terminal.getFocusManager().redraw(false) when connected. */
 public void requestRedraw(){if(terminal!=null)terminal.getFocusManager().redraw(false);}
 /** Stub only: the stock screen init connecting every widget of the tree. */
 public void connectTree(){if(terminal==null)terminal=new com.elektrobit.hmi.widgets.manager.TerminalPorsche();for(int i=0;i<children.size();i++){Widget c=(Widget)children.get(i);c.terminal=terminal;c.connectTree();}}
 /** Stub of the stock paint pass: LabelRenderer.initRoot adds its drawable to
  *  getParentRenderer(); a container without a renderer makes that null (NPE). */
 public void paint(){if(!visible)return;for(int i=0;i<children.size();i++){Widget c=(Widget)children.get(i);
  if(renderer==null && c instanceof Label && c.visible)throw new NullPointerException("OEM LabelRenderer.initRoot: getParentRenderer() is null under "+name);c.paint();}}
 /** Stub of the stock per-frame pass (Widget.managePaint): visible children, recursively. */
 public void managePaint(){if(!visible)return;for(int i=0;i<children.size();i++)((Widget)children.get(i)).managePaint();}
 /** Stub of the stock touch dispatch: children in order, until one consumes the event. */
 public void touchScreenPressed(de.audi.atip.hmi.event.GestureEvent e,int x,int y){dispatch(0,e,x,y);}
 public void touchScreenReleased(de.audi.atip.hmi.event.GestureEvent e,int x,int y){dispatch(1,e,x,y);}
 public void touchScreenMoved(de.audi.atip.hmi.event.GestureEvent e,int x,int y){dispatch(2,e,x,y);}
 public void touchScreenFlicked(de.audi.atip.hmi.event.GestureEvent e,int x,int y){dispatch(3,e,x,y);}
 void dispatch(int k,de.audi.atip.hmi.event.GestureEvent e,int px,int py){
  for(int i=0;i<children.size() && !e.isConsumed();i++){Widget c=(Widget)children.get(i);
   if(!c.visible || px<c.x || py<c.y || px>=c.x+c.w || py>=c.y+c.h)continue;
   int cx=px-c.x,cy=py-c.y;
   if(k==0)c.touchScreenPressed(e,cx,cy);else if(k==1)c.touchScreenReleased(e,cx,cy);else if(k==2)c.touchScreenMoved(e,cx,cy);else c.touchScreenFlicked(e,cx,cy);}}
 public void setDDSFocusPriority(int p){priority=p;}public int getDDSFocusPriority(){return priority;}
 protected void requestDDSFocus(Widget target,int p){focus=target;}protected void dropDDSFocus(Widget target){if(focus==target)focus=null;}
}''',
'com/elektrobit/hmi/widgets/core/ScreenWidget.java': 'public class ScreenWidget extends Widget implements de.audi.atip.hmi.view.Screen {public ScreenWidget(){super();}}',
'com/elektrobit/hmi/widgets/core/Label.java': 'public class Label extends Widget {String text="";public Label(int x,int y,int w,int h){super(x,y,w,h);}public void setText(String s){if(text!=s && renderer==null)throw new NullPointerException("OEM Label.setText requires renderer");text=s;}public String getText(){return text;}public void setYBaseline(int n){}public void setButtonType(int n){}public void setTouchAreaMode(int n){}}',
'com/elektrobit/hmi/widgets/core/Button.java': 'public class Button extends Widget {public static final int CHOICE_VALUE_CHECKT=1,CHOICE_VALUE_UNCHECKT=0,FLAG_CHOICE_VALUE_CHANGED=512;protected int modelValue;public boolean isChecked(){return modelValue==1;}public Button(int x,int y,int w,int h){super(x,y,w,h);}public void setLongPressTime(int n){}public void fireEvent(){}/** As stock Button.changeMenuItemHeightAndNotifyParent. */public void changeMenuItemHeightAndNotifyParent(int d){setH(h+d);if(parent instanceof Button)((Button)parent).changeMenuItemHeightAndNotifyParent(d);else if(parent instanceof AlignmentGroup)((AlignmentGroup)parent).changeMenuItemHeightAndNotifyParent(d);else if(parent instanceof ListMenu)((ListMenu)parent).menuItemSizeChanged(true);}public void touchScreenPressed(de.audi.atip.hmi.event.GestureEvent e,int x,int y){super.touchScreenPressed(e,x,y);e.consume();}public void touchScreenReleased(de.audi.atip.hmi.event.GestureEvent e,int x,int y){super.touchScreenReleased(e,x,y);if(!e.isConsumed()){e.consume();fireEvent();}}}',
'com/elektrobit/hmi/widgets/core/AlignmentGroup.java': '/** As stock AlignmentGroup.changeMenuItemHeightAndNotifyParent (setHChecked, then Button, AlignmentGroup or the menu). */ public class AlignmentGroup extends Widget {public AlignmentGroup(int x,int y,int w,int h){super(x,y,w,h);}public void changeMenuItemHeightAndNotifyParent(int d){setH(h+d);if(parent instanceof Button)((Button)parent).changeMenuItemHeightAndNotifyParent(d);else if(parent instanceof AlignmentGroup)((AlignmentGroup)parent).changeMenuItemHeightAndNotifyParent(d);else if(parent instanceof ListMenu)((ListMenu)parent).menuItemSizeChanged(true);}}',
'com/elektrobit/hmi/widgets/core/HGroup.java': 'public class HGroup extends AlignmentGroup {public HGroup(int x,int y,int w,int h){super(x,y,w,h);}public void setItemSpacing(int[] n){}}',
'com/elektrobit/hmi/widgets/core/renderer/HGroupRenderer.java': 'public class HGroupRenderer extends WidgetRenderer {public HGroupRenderer(com.elektrobit.hmi.widgets.core.Widget w){}}',
'com/elektrobit/hmi/widgets/core/VGroup.java': 'public class VGroup extends AlignmentGroup {public VGroup(int x,int y,int w,int h){super(x,y,w,h);}public void setItemSpacing(int[] n){}}',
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
 /** Stock menuItemSizeChanged ends in updateItemPositions; the stub lays the items out by height. */
 public int sizeChanges;
 public void menuItemSizeChanged(boolean b){sizeChanges++;alignToTop();}
}''',
'com/elektrobit/hmi/widgets/core/renderer/WidgetRenderer.java': 'public class WidgetRenderer {int[] widths,heights;public void update(int flags){}public void setBitmapIds(int[] v){}public void setBitmapWidths(int[] v){widths=v;}public void setBitmapHeights(int[] v){heights=v;}public int[] getBitmapWidths(){return widths;}public int[] getBitmapHeights(){return heights;}public void setFonts(com.elektrobit.hmi.widgets.manager.FontWrapper[] f){}public void setColors(int[] v){}public float scaleX=1,scaleY=1;public void setScaleX(float v){scaleX=v;}public void setScaleY(float v){scaleY=v;}}',
'com/elektrobit/hmi/widgets/core/renderer/WidgetContainerRenderer.java': 'public class WidgetContainerRenderer extends WidgetRenderer {public WidgetContainerRenderer(com.elektrobit.hmi.widgets.core.Widget w){}}',
'de/audi/atip/hmi/event/GestureEvent.java': 'public class GestureEvent {boolean consumed;public void consume(){consumed=true;}public boolean isConsumed(){return consumed;}}',
'com/elektrobit/hmi/widgets/core/WidgetContainer.java': 'public class WidgetContainer extends Widget {public WidgetContainer(int x,int y,int w,int h){super(x,y,w,h);}}',
'com/elektrobit/hmi/widgets/core/Image.java': 'public class Image extends Widget {public static int carType;public boolean depends;public String uri;public Image(int x,int y,int w,int h){super(x,y,w,h);}public void setDependsOnCarModelAndType(boolean b){depends=b;}public int getBitmapIdx(){if(!depends)return 0;if(carType==-99)throw new IllegalStateException("no car type");return carType;}public void setResourceLocatorToURI(String s){uri=s;}public int hAlign=-1,vAlign=-1;public void setHAlign(int n){hAlign=n;}public int getHAlign(){return hAlign;}public void setVAlign(int n){vAlign=n;}public int getVAlign(){return vAlign;}}',
'com/elektrobit/hmi/widgets/core/renderer/ImageRenderer.java': 'public class ImageRenderer extends WidgetRenderer {public int[] ids;public int scaleMode;public ImageRenderer(com.elektrobit.hmi.widgets.core.Widget w){w.setRenderer(this);}public void setBitmapIds(int[] v){ids=v;}public void setScaleMode(int n){scaleMode=n;}}',
'com/elektrobit/hmi/widgets/core/renderer/GlowButtonRenderer.java': 'public class GlowButtonRenderer extends WidgetRenderer {public GlowButtonRenderer(com.elektrobit.hmi.widgets.core.Widget w){}}',
'com/elektrobit/hmi/widgets/core/MultiLine.java': '''
/** Stub. setText as stock (needs renderer and terminal: OEM splitText NPE), then
 *  the stock rebuild height logic transcribed from the MU0815 bytecode:
 *  rebuildMultiLine (first rebuild or a changed row count) -> doCheckedHeightChange
 *  -> notifyParentSizeChange (AbstractMenu: menuItemSizeChanged; VGroup with a
 *  non-zero difference: changeMenuItemHeightAndNotifyParent). Rows: one per
 *  "\\n" part (StringUtility.wrapOnLineBreak; "" is one row), at most maxNumLines;
 *  width wrapping is not modelled (no fonts here). */
public class MultiLine extends Widget {
 String text="";int maxNumLines=1,lineSpacing,rows;final int maxHeight;boolean firstRebuild=true;
 public MultiLine(int x,int y,int w,int h){super(x,y,w,h);maxHeight=h;}
 public void setText(String s){if(renderer==null)throw new NullPointerException("MultiLine without renderer");if(getTerminalImpl()==null)throw new NullPointerException("OEM MultiLine.splitText: getTerminalImpl().getStringUtility() before the widget is connected");text=s;rebuild();}
 void rebuild(){int before=rows;int n=1;for(int i=0;i<text.length();i++)if(text.charAt(i)==10)n++;rows=Math.min(n,maxNumLines);
  if(firstRebuild || before!=rows){int d=doCheckedHeightChange(rows);notifyParentSizeChange(d);firstRebuild=false;}}
 protected int doCheckedHeightChange(int n){if(maxNumLines<=1)return 0;int d=0,k=maxNumLines-n;
  if(k>0)d=Math.max(1,maxHeight-k*lineSpacing)-h;else if(k<0)d=maxHeight-h;else if(h<maxHeight)d=maxHeight-h;
  if(d!=0)setH(h+d);return d;}
 private void notifyParentSizeChange(int d){if(parent instanceof ListMenu)((ListMenu)parent).menuItemSizeChanged(true);else if(parent instanceof VGroup && d!=0)((VGroup)parent).changeMenuItemHeightAndNotifyParent(d);}
 public String getText(){return text;}public void setMaxNumLines(int n){maxNumLines=n;}public void setWrapMode(int n){}public void setLineSpacing(int n){lineSpacing=n;}}''',
'com/elektrobit/hmi/widgets/core/renderer/MultiLineRenderer.java': 'public class MultiLineRenderer extends WidgetRenderer {public MultiLineRenderer(com.elektrobit.hmi.widgets.core.Widget w){}}',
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
