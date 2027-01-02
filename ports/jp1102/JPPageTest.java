package local.pcm4;

import de.audi.atip.base.IFrameworkAccess;
import de.audi.atip.hmi.event.*;
import de.audi.atip.storage.IStorageAccess;
import de.audi.tghu.car.hmi.pgen2high.CarScreenFactory;
import de.audi.tghu.hmi.core.IHMIServiceCore;
import de.audi.tghu.hmi.core.IHMITerminalCore;
import de.esolutions.hmi.widgets.core.controllers.AbstractWidget;
import de.esolutions.hmi.widgets.pgen2.*;
import de.esolutions.hmi.widgets.pgen2.controllers.*;
import de.esolutions.hmi.widgets.pgen2.menu.*;
import java.lang.reflect.*;
import org.dsi.ifc.bluetooth.TrustedDevice;
import de.audi.app.terminalmode.device.*;
import java.nio.file.*;
import java.util.*;
import java.util.concurrent.*;
import static local.pcm4.Pcm4acPage.*;

/** Host only. The JP factory and PGen2 controllers come from the exact JXE.
 * A proxy supplies missing car services. No screen is connected to a GPU. */
public final class JPPageTest implements InvocationHandler {
    static final Queue<Runnable> queue=new ConcurrentLinkedQueue<Runnable>();
    static final Map<Object,Integer> db=new ConcurrentHashMap<Object,Integer>();
    static Locale language=Locale.JAPAN;
    static int events,lastmode=7,changes;
    static Object proxy(Class type){
        return Proxy.newProxyInstance(type.getClassLoader(),new Class[]{type},new JPPageTest());
    }
    public Object invoke(Object owner,Method method,Object[] args){
        Class t=method.getReturnType();
        String name=method.getName();
        if("requestRemoveAuthentication".equals(name)){removed=(String)args[0];removals++;return null;}
        if("getModel".equals(name))return null;
        if("getLastmode".equals(name))return lastmode;
        if("isValidLastmode".equals(name))return (Integer)args[0]==54;
        if("setLastmode".equals(name)){
            check((Integer)args[0]==-1 && (Boolean)args[2],"wrong lastmode call");
            changes++;lastmode=(Integer)args[1];return null;
        }
        if("getInt".equals(name))return db.getOrDefault(args[1],(Integer)args[2]);
        if("setInt".equals(name)){db.put(args[1],(Integer)args[2]);return null;}
        if("fireSMEvent".equals(name))events++;
        if("postEvent".equals(name) && args[0] instanceof RunnableEvent)
            queue.add(((RunnableEvent)args[0]).getRunnable());
        if(t==de.audi.atip.log.LogChannel.class)return de.audi.atip.log.NullLogChannel.getInstance();
        if(t.isInterface() && t.isAssignableFrom(IHMITerminalCore.class))return proxy(IHMITerminalCore.class);
        if(t==de.audi.atip.i18n.Language.class)return new de.audi.atip.i18n.Language(-1,"ja","ja","ja",0,language);
        if(t.isInterface())return proxy(t);
        if(t.isPrimitive() && t!=Void.TYPE)return Array.get(Array.newInstance(t,1),0);
        return null;
    }
    static void check(boolean ok,String reason){
        if(!ok)throw new AssertionError(reason);
    }
    static void write(String path,String value)throws Exception{
        Path f=Paths.get(path);
        check(!f.isAbsolute() && !path.contains(".."),"path not isolated");
        Files.createDirectories(f.getParent());
        Files.write(f,value.getBytes("US-ASCII"));
    }
    static void click(Item row){
        check(row.getEvent()==0 && row.getTrigger()==row,"factory event on added row");
        row.getTable().onCellTyped(row,null,0,0,0,0,0);
    }
    static void drain() {
        Runnable job;
        while((job=queue.poll())!=null)job.run();
    }
    static void bind(LabelControllerPGen2 label)throws Exception{
        // PGen2 formats text only in a connected initialization context.
        label.setInitContext((de.audi.tghu.hmi.core.IInitializationContext)proxy(de.audi.tghu.hmi.core.IInitializationContext.class));
        Field state=de.esolutions.hmi.widgets.core.controllers.AbstractWidgetController.class.getDeclaredField("connectionState");
        state.setAccessible(true);state.setInt(label,1);
        label.updateContent();
    }
    static void bind(Item item)throws Exception{bind(item.heading);bind(item.detail);}
    static void expect(int profile)throws Exception{
        for(int i=0;i<60;i++){
            drain();
            if(Pcm4acSettings.currentProfile()==profile && !Pcm4acSettings.uiBusy())break;
            Thread.sleep(50);
        }
        drain();
        check(Pcm4acSettings.currentProfile()==profile && !Pcm4acSettings.uiBusy(),"wanted "+profile+" got "+
            Pcm4acSettings.currentProfile()+" "+Pcm4acSettings.currentResult());
        check(db.get(Pcm4acSettings.PROFILE_KEY)==(Pcm4acSettings.TAG|profile),"save not persisted");
    }
    static Panel panel(ScreenWidgetPGen2 root) {
        ContainerControllerPGen2 area=(ContainerControllerPGen2)root.getMainArea();
        Panel page=null;
        for(int i=0;i<area.getChildrenSize();i++)if(area.getChild(i) instanceof Panel){
            check(page==null,"duplicate page");page=(Panel)area.getChild(i);
        }
        return page;
    }
    static void key(ScreenWidgetPGen2 root,int code) {
        KeyEvent press=new KeyEvent(null,KeyEvent.KEY_PRESSED,code,0);
        KeyEvent release=new KeyEvent(null,KeyEvent.KEY_RELEASED,code,0);
        root.keyPressed(press);root.keyReleased(release);
        check(press.isConsumed() && release.isConsumed(),"back key escaped");
    }
    static void touch(Panel page){
        GestureEvent g=new GestureEvent(null,10903,System.currentTimeMillis(),0,0,0);
        page.back.handleWidgetTyped(g,0,0);
        check(g.isConsumed(),"title back");
    }
    static String removed;
    static int removals;
    static class TestPhone extends TMDeviceControl {
        TMDevice device;
        int stops;
        TestPhone(){super(null,null,null,null,null,null);}
        public TMDevice getTmDevice(){return device;}
        public void deactivateDevice(){stops++;}
    }
    static Hashtable table(String name)throws Exception{
        Field f=Pcm4acWirelessFix.class.getDeclaredField(name);
        f.setAccessible(true);return (Hashtable)f.get(null);
    }
    static void state(String state)throws Exception{
        write(Devices.RAM+"jp-state",System.currentTimeMillis()+"-22-1 "+state);
    }
    static TrustedDevice phone(String addr){
        TrustedDevice x=new TrustedDevice();x.deviceName="iPhone\n\u202e";x.deviceAddress=addr;
        return x;
    }
    static void devices(Panel p)throws Exception{
        Devices d=p.phones;
        TrustedDevice a=phone("AB-89-67-45-23-01"),b=phone("10:20:30:40:50:60");
        final String A="bt:01:23:45:67:89:AB",B="bt:10:20:30:40:50:60",both=" "+A+" "+B;
        TrustedDevice[] pair={a,b};
        Pcm4acBluetoothProbe.btState(0,1);
        Pcm4acBluetoothProbe.trustedDevices(pair,1);
        state("idle"+both);
        Files.createDirectories(Paths.get(Devices.PREF).getParent());
        click(d.manage);
        check(p.picker==MANAGE && d.menu.isVisible() && !p.settings.isVisible(),"open phones");
        check(d.cells[0].heading.getText().equals("iPhone · 23:01") && d.cells[1].heading.getText().endsWith("50:60"),"same names");
        Pcm4acBluetoothProbe.trustedDevices(new TrustedDevice[]{b,a},1);
        click(d.cells[0]);check(d.target[2].equals(a.deviceAddress),"reorder changed target");
        check(!d.cells[3].available,"early delete enabled");
        click(d.cells[2]);check(A.equals(Devices.read(Devices.PREF,24)),"prefer selected SDK key");
        click(d.cells[2]);check(!Files.exists(Paths.get(Devices.PREF)),"clear preference");
        state("usb"+both);click(d.cells[1]);check(!d.cells[1].available && !d.cells[3].available,"USB preemption");
        write(Devices.RAM+"jp-state","1-2-3 idle"+both);
        p.refresh();check(!d.cells[1].available,"stale daemon");
        state("idle "+B);p.refresh();check(!d.cells[1].available && !d.cells[2].available,"BT-only phone");
        state("idle"+both+" bt:AB:89:67:45:23:01");p.refresh();
        check(!d.cells[1].available,"opposite byte orders ambiguous");
        state("idle"+both);p.refresh();click(d.cells[1]);
        String path=Devices.RAM+"jp-request";
        check(Devices.read(path,128).endsWith(" connect "+A) && !d.cells[1].available,"exact connect");
        Files.delete(Paths.get(path));
        TestPhone c=(TestPhone)sun.reflect.ReflectionFactory.getReflectionFactory()
            .newConstructorForSerialization(TestPhone.class,Object.class.getDeclaredConstructor()).newInstance();
        c.device=new TMDevice(new TMDeviceID(A,de.audi.app.terminalmode.SmartphoneManager.SmartphoneType.CARPLAY));
        table("wireless").put(A,Boolean.TRUE);table("listed").put(A,Boolean.TRUE);table("live").put(c,2);
        check(Pcm4acWirelessFix.jpConnectingTimeout(14000L,null)==14000L,"unidentified connection");
        check(Pcm4acWirelessFix.jpConnectingTimeout(14000L,c)==65000L,"JP9 wireless connecting");
        check(Pcm4acWirelessFix.jpNext(2500L,1000L,true,1)>0,"debounce");
        check(Pcm4acWirelessFix.jpNext(5000L,3020L,true,2)<0,"yield to USB");
        check(Pcm4acWirelessFix.jpNext(5000L,3020L,false,2)>0,"live or popup");
        check(Pcm4acWirelessFix.jpNext(64500L,0,false,25)==500L,"remaining time");
        check(Pcm4acWirelessFix.jpNext(65000L,0,false,26)==0,"wireless deadline");
        org.dsi.ifc.smartphoneintegration.Device usb=new org.dsi.ifc.smartphoneintegration.Device();
        usb.connectionType=1;usb.connectionMethod=4;
        org.dsi.ifc.smartphoneintegration.Device[] attached=new org.dsi.ifc.smartphoneintegration.Device[]{usb};
        Field stamp=Pcm4acWirelessFix.class.getDeclaredField("jpUsbSince");stamp.setAccessible(true);
        Pcm4acSmiProbe.devices(attached,1);
        check(stamp.getLong(null)>0,"observed valid wired target");
        Pcm4acSmiProbe.devices(attached,2);
        check(stamp.getLong(null)==0,"invalid discovery");
        usb.connectionMethod=2; Pcm4acSmiProbe.devices(attached,1);
        check(stamp.getLong(null)==0,"not USB CarPlay");
        usb.connectionMethod=4;
        Pcm4acSmiProbe.devices(new org.dsi.ifc.smartphoneintegration.Device[]{usb,usb},1);
        check(stamp.getLong(null)==0,"ambiguous USB");
        Pcm4acSmiProbe.devices(null,1);
        System.out.println("PASS JP13 pending Wi-Fi yield, debounce and live session guard");
        table("wireless").clear();
        check(Pcm4acWirelessFix.jpConnectingTimeout(14000L,c)==14000L,"factory USB timer");
        table("wireless").put(A,Boolean.TRUE);
        table("live").clear();
        Files.createDirectories(Paths.get(Pcm4acWirelessFix.POPUP).getParent());
        c.device.setUserAcceptState(TMDevice.UserAcceptState.TM_SELECTED);
        check(!Pcm4acWirelessFix.skipPopup(c.device),"stock confirmation required");
        check(!Pcm4acWirelessFix.resumeLive(c) && table("asking").containsKey(A),"tap is not consent");
        c.device.setUserAcceptState(TMDevice.UserAcceptState.DISCLAIMER_ACCEPTED);
        check(!Pcm4acWirelessFix.resumeLive(c) && !table("asking").containsKey(A)
            && !Files.exists(Paths.get(Pcm4acWirelessFix.POPUP)),"release marker before SI is live");
        table("live").put(c,2);
        System.out.println("PASS JP9 stock consent before SI, wireless-only Connecting clock");
        state(A+both);p.refresh();
        check(d.cells[1].available && !d.cells[3].available && !Pcm4acWirelessFix.disconnectOne(B),"wrong owner");
        click(d.cells[1]);check(c.stops==1 && Devices.read(path,128).endsWith(" pause "+A),"native disconnect");
        table("live").clear();Files.delete(Paths.get(path));state("idle"+both);p.refresh();
        org.dsi.ifc.smartphoneintegration.Device wlan=new org.dsi.ifc.smartphoneintegration.Device();
        wlan.connectionType=2;wlan.connectionMethod=2;wlan.deviceID=7;wlan.deviceAddress=A;
        org.dsi.ifc.smartphoneintegration.Device[] air={wlan};
        Pcm4acWirelessFix.devices(air);Pcm4acSmiProbe.devices(air,1);Pcm4acSmiProbe.wirelessState(7,2);
        table("live").put(c,2);
        String r=Devices.RAM;
        Files.delete(Paths.get(r+"jp-state"));
        write(r+"jp15-ready","jp971-public-v2\n");
        check(Pcm4acWirelessFix.jp191Phone()==null,"inactive TMDevice");
        Field link=TMDevice.class.getDeclaredField("connectionState");link.setAccessible(true);
        link.set(c.device,TMDevice.ConnectionState.ACTIVE);
        p.refresh();
        check("native".equals(Devices.status()[1]) && !d.cells[1].available && !d.cells[2].available,"readback without exit");
        write(r+"jp18-control-lost","12-23-1\n");write(r+"jp191-owner","12-23-1 "+B+"\n");p.refresh();
        check(!d.cells[1].available,"wrong phone receipt");
        write(r+"jp191-owner","12-23-1 "+A+"\n");p.refresh();
        check(d.cells[1].available && "backup".equals(d.shown) && !d.cells[3].available,"single active fallback");
        write(r+"jp18-control-lost","12-23-2\n");write(r+"jp191-owner","12-23-2 "+A+"\n");
        click(d.cells[1]);check(c.stops==1,"generation changed");
        d.until=0;p.refresh();write(r+"jp-request","busy");click(d.cells[1]);
        check(c.stops==1,"pending request");Files.delete(Paths.get(path));
        Pcm4acSmiProbe.devices(air,2);p.refresh();check(!d.cells[1].available,"invalid SI");
        Pcm4acSmiProbe.devices(new org.dsi.ifc.smartphoneintegration.Device[]{wlan,usb},1);
        p.refresh();check(!d.cells[1].available,"USB preemption");
        Pcm4acSmiProbe.devices(air,1);table("live").put(c,1);p.refresh();
        check(!d.cells[1].available,"not started");table("live").put(c,2);
        Pcm4acBluetoothProbe.trustedDevices(new TrustedDevice[]{a,b,phone("01:23:45:67:89:AB")},1);
        p.refresh();check(!d.cells[1].available,"ambiguous stock roster");
        Pcm4acBluetoothProbe.trustedDevices(pair,1);p.refresh();
        write(r+"jp191-gate","restart");click(d.cells[1]);
        check(c.stops==1 && !Files.exists(Paths.get(r+"jp191-hold")),"cutover exclusion");
        Files.delete(Paths.get(r+"jp191-gate"));d.until=0;p.refresh();
        state("idle"+both);click(d.cells[1]);check(c.stops==1 && !Files.exists(Paths.get(path)),"service racing");
        Files.delete(Paths.get(r+"jp-state"));p.refresh();click(d.cells[1]);click(d.cells[1]);
        check(c.stops==2 && !Files.exists(Paths.get(path)) && Devices.read(r+"jp191-hold",24).equals(A)
             && !Files.exists(Paths.get(r+"jp191-gate")),"one native disconnect with hold");
        table("live").clear();Pcm4acSmiProbe.wirelessState(7,0);p.refresh();
        check("recovering".equals(Devices.status()[1]) && !d.cells[1].available,"no false connection");
        for(String name:new String[]{"jp191-hold","jp18-control-lost","jp191-owner","jp15-ready"})Files.delete(Paths.get(r+name));
        state("idle"+both);p.refresh();check(d.cells[1].available,"explicit dial after restart");
        System.out.println("PASS JP191 readback, outage, wrong phone, ambiguity, USB, gate, stale tap, single native cut, resume");
        Field f=Pcm4acBluetoothProbe.class.getDeclaredField("INSTANCE");f.setAccessible(true);
        ((Pcm4acBluetoothProbe)f.get(null)).onSince=System.currentTimeMillis()-20000;
        state("idle"+both+" bt:AB:89:67:45:23:01");p.refresh();
        check(!d.cells[3].available,"two SDK byte orders enabled deletion");
        state("idle"+both);p.refresh();click(d.cells[3]);check(d.confirm && removals==0,"must confirm");
        Pcm4acBluetoothProbe.trustedDevices(new TrustedDevice[]{a,b,phone("01:23:45:67:89:AB")},1);
        click(d.cells[1]);check(removals==0 && !d.cells[3].available,"reversed device during confirm");
        Pcm4acBluetoothProbe.trustedDevices(pair,1);p.refresh();click(d.cells[3]);
        state("idle"+both+" bt:AB:89:67:45:23:01");click(d.cells[1]);
        check(removals==0 && !d.cells[3].available,"conflicting policy during confirm");
        state("idle"+both);p.refresh();click(d.cells[3]);
        click(d.cells[0]);check(!d.confirm && removals==0,"cancel");
        click(d.cells[3]);Pcm4acBluetoothProbe.trustedDevices(new TrustedDevice[]{b},1);
        click(d.cells[1]);check(removals==0,"stale confirmation");
        touch(p);check(p.picker==MANAGE && d.target==null,"detail back");
        Pcm4acBluetoothProbe.trustedDevices(pair,1);click(d.cells[1]);click(d.cells[0]);
        click(d.cells[3]);check(d.confirm,"retry confirm");click(d.cells[1]);
        check(removals==1 && a.deviceAddress.equals(removed),"remove exactly the OEM address");
        Pcm4acBluetoothProbe.trustedDevices(new TrustedDevice[]{b},1);p.refresh();
        check(d.target==null && d.frozen.length==1,"waited for DSI");
        Pcm4acBluetoothProbe.trustedDevices(null,0);p.refresh();check(Pcm4acBluetoothProbe.roster()==null,"invalid refresh");
        Pcm4acBluetoothProbe.trustedDevices(new TrustedDevice[]{a,a},1);
        check(Pcm4acBluetoothProbe.roster()==null,"duplicate address");
        Pcm4acBluetoothProbe.trustedDevices(new TrustedDevice[]{a,b,phone("10:11:12:13:14:15"),
            phone("10:11:12:13:14:16"),phone("10:11:12:13:14:17")},1);
        click(d.cells[0]);click(d.cells[4]);check(d.offset==4 && d.cells[0].heading.getText().endsWith("14:17"),"page two");
        Pcm4acBluetoothProbe.btState(1,1);p.refresh();
        check(Pcm4acBluetoothProbe.roster()==null,"radio off");
        touch(p);check(p.picker==NO_PICKER && p.settings.isVisible(),"phones back");
        System.out.println("PASS JP native phones: trusted list, ordering, name collisions, target, USB, stale status, connect, disconnect, priority, confirm, remove, paging");
    }
    public static void main(String[] args)throws Exception{
        check(Pcm4acSettings.BASE.startsWith("u/"),"use page_sandbox first");
        IFrameworkAccess framework=(IFrameworkAccess)proxy(IFrameworkAccess.class);
        AbstractWidget.setFrameworkAccess(framework);
        AbstractWidget.setHMIService((IHMIServiceCore)proxy(IHMIServiceCore.class));
        // Supply the disabled screen-debug flag without starting native rendering.
        Field field=de.esolutions.hmi.widgets.core.HMITerminalImplCore.class.getDeclaredField("ealManager");
        field.setAccessible(true);
        field.set(null,sun.reflect.ReflectionFactory.getReflectionFactory()
            .newConstructorForSerialization(EALManagerPGen2.class,Object.class.getDeclaredConstructor()).newInstance());
        CarScreenFactory cf=new CarScreenFactory(framework);
        Method m=cf.getClass().getDeclaredMethod("createScreen",Integer.TYPE,Integer.TYPE);
        m.setAccessible(true);
        String base=Pcm4acSettings.BASE;
        write("u/tm/sentinel","");
        ScreenWidgetPGen2 stock=(ScreenWidgetPGen2)m.invoke(cf,600166,0);
        check(panel(stock)==null,"absent opt-in changed CAR");
        write(base+"page-enabled","add\n");
        check(panel((ScreenWidgetPGen2)m.invoke(cf,600166,1))==null,"non-main terminal");
        ScreenWidgetPGen2 root=(ScreenWidgetPGen2)m.invoke(cf,600166,0);
        Panel p=panel(root);
        check(p!=null,"CAR entry not installed");
        bind(p.phones.manage);for(Item i:p.phones.cells)bind(i);
        bind(p.entry);bind(p.title);
        for(Item item:p.rows)bind(item);
        for(Item item:p.buttons)bind(item);
        check(decorate(root,0)==root && panel(root)==p,"repeat attachment");
        check(!p.open && p.stock.isVisible() && !p.isVisible(),"initial visibility");
        check(changes==0 && lastmode==7,"factory changed Lastmode");
        check(p.entry.heading.getText().equals(new Text(Locale.JAPAN).title()),"Japanese title");
        check(p.stock.getParent()==p.getParent(),"CAR menu parent");
        check(p.entry.getParent()!=null || p.entry.getTable()==p.stock,"unattached entry");
        write(INSTALL_RECORD,"version=0.8.2\npackage=alt-screen\n");
        p.stock.setX(704);
        click(p.entry);
        check(p.open && p.isVisible() && !p.stock.isVisible() && p.getX()==704,"RHD open");
        check(changes==1 && lastmode==54,"CAR to MyScreen");
        check(p.rows.length==16 && !p.rows[MODE].available && !p.rows[WAIT].available,"startup gates");
        check(!p.rows[AGGR].available && !p.rows[EARLY].available && !p.rows[FLAG_ROW].available && !p.rows[PAIR].available,"wired-only controls");
        check(!p.rows[FLAG_ROW+4].available,"no route without bridge");
        write(Flags.statePath,"vehicle=1\neap=0\nmotion=1\nzoom=1\ntbt=1\nwait=15\nnavwait=20\n");
        p.refresh();
        check(!p.rows[FLAG_ROW+4].available && !p.rows[WAIT].available,"wired build ignores wireless state");
        check(!new java.io.File(Flags.requestPath).exists(),"no request on wired build");
        new java.io.File(Flags.statePath).delete();
        p.refresh();check(!p.rows[FLAG_ROW+4].available,"route rejection");
        check(p.rows[VERSION].detail.getText().indexOf("JP POG24")>=0 &&
            p.rows[VERSION].detail.getText().indexOf("0.8.2")>=0,"version");
        for(int i=0;i<ORDER.length;i++){
            Item row=p.rows[ORDER[i]];
            check(row.heading.getText().length()>0 && row.detail.getText().length()>0,"empty row "+i);
        }
        key(root,15);
        check(!p.open && p.stock.isVisible() && p.original.isVisible() && p.originalBack.isVisible(),"stock back");
        write(base+"settings-enabled","full\n");write(base+"initialize-settings","");
        write(base+"cluster-view","map-only\n");
        Pcm4acSettings.attach((IStorageAccess)proxy(IStorageAccess.class),proxy(Class.forName("de.audi.tghu.storage.StorageProvider")));
        expect(257);
        click(p.entry);
        check(p.open && p.rows[MODE].available,"re-open");
        click(p.rows[MODE]);
        check(p.picker==MODE && !p.buttons[3].isVisible() && !p.settings.isVisible(),"mode picker");
        click(p.rows[CLUSTER]);
        check(!Pcm4acSettings.uiBusy(),"tap through");
        key(root,41);check(p.picker==NO_PICKER && p.open,"cancel picker "+p.picker+" "+p.open+" "+NO_PICKER+" "+p.previousDown);
        int[] values={257,258,256};
        for(int i=2;i>=0;i--){
            click(p.rows[MODE]);click(p.buttons[i]);expect(values[i]);
            // The settings worker clears uiBusy before it posts notifyUi.
            // Wait for the dispatcher event without forcing a refresh or a second tap.
            for(int n=0;n<100 && !p.rows[MODE].detail.getText().equals(p.labels.modeName(i));n++){
                Thread.sleep(10);
                drain();
            }
            check(p.rows[MODE].detail.getText().equals(p.labels.modeName(i)),"mode label "+i);
        }
        click(p.rows[SPEED]);expect(261);
        click(p.rows[ETA]);expect(277);
        click(p.rows[CLUSTER]);expect(21);
        click(p.rows[CLUSTER]);expect(277);
        click(p.rows[PROFILE]);click(p.rows[VERSION]);
        check(p.picker==NO_PICKER && !Pcm4acSettings.uiBusy(),"fixed JP profile");
        touch(p);check(!p.open,"touch back");
        language=Locale.SIMPLIFIED_CHINESE;
        write(INSTALL_RECORD,"version=0.8.2\npackage=full\n");
        write(Flags.statePath,"vehicle=1\neap=0\nmotion=1\nzoom=1\ntbt=1\nwait=15\nnavwait=20\n");
        write(Pcm4acPairWindow.ENABLED.getPath(),"on\n");
        write(Pcm4acPairWindow.ACTIVE.getPath(),"active\n");
        Pcm4acPairWindow.bluetooth((org.dsi.ifc.bluetooth.DSIBluetooth)proxy(org.dsi.ifc.bluetooth.DSIBluetooth.class));
        Pcm4acPairWindow.accessibleMode(3,false,1);
        click(p.entry);
        check(p.labels.column==5,"locale on reopen");
        check(p.rows[PAIR].available && Pcm4acPairWindow.INSTANCE.blocked()==null,"BT before daemon");
        state("usb");p.refresh();check(!p.rows[PAIR].available,"usb busy");
        state("busy");p.refresh();check(!p.rows[PAIR].available,"daemon busy");
        write(Devices.RAM+"jp-state","1-2-3 idle");p.refresh();
        Pcm4acBluetoothProbe.btState(0,1);
        Pcm4acBluetoothProbe.trustedDevices(new TrustedDevice[0],1);
        click(p.rows[PAIR]);drain();
        check(Pcm4acPairWindow.windowOpen() && Pcm4acPairWindow.WINDOW.isFile(),"pair before AP");
        click(p.rows[PAIR]);drain();
        check(!Pcm4acPairWindow.windowOpen() && !Pcm4acPairWindow.WINDOW.exists(),"stop pairing");
        // Synthetic sequential addresses for the trusted-device fixture.
        TrustedDevice first=phone("10:11:12:13:14:15");
        Pcm4acBluetoothProbe.trustedDevices(new TrustedDevice[]{first},1);
        String key="10:11:12:13:14:15";
        java.nio.file.Path probe=Paths.get("u/tm/carplay_bt_probe");
        long now=System.currentTimeMillis();
        check(Pcm4acBluetoothProbe.jpPending() && !Files.exists(probe),"bond queued, stale receipt ignored");
        check(Pcm4acBluetoothProbe.jpTick(now+450000),"late AP still waiting");
        state("idle");p.refresh();
        check(!Pcm4acBluetoothProbe.jpTick(now+458000) && !Pcm4acBluetoothProbe.jpPending(),"late AP resumes");
        String sent=new String(Files.readAllBytes(probe),"UTF-8");
        check(sent.startsWith(key+" ") && sent.trim().endsWith(" pair"),"exact trusted device");
        Pcm4acBluetoothProbe.jpTick(now+459000);
        check(sent.equals(new String(Files.readAllBytes(probe),"UTF-8")),"no replay");
        Files.delete(probe);
        write(Devices.RAM+"jp-state","1-2-3 idle");
        Pcm4acBluetoothProbe.jpDefer(key,now,false);p.refresh();
        click(p.rows[PAIR]);drain();check(!Pcm4acBluetoothProbe.jpPending(),"CAR cancel");
        Pcm4acBluetoothProbe.jpDefer(key,now,false);
        check(!Pcm4acBluetoothProbe.jpTick(now+600000),"expired");
        Pcm4acBluetoothProbe.jpDefer(key,now,false);state("usb");
        check(!Pcm4acBluetoothProbe.jpTick(now),"USB takes precedence");
        write(Devices.RAM+"jp-state","1-2-3 idle");
        Pcm4acBluetoothProbe.jpDefer(key,now,false);
        Pcm4acBluetoothProbe.trustedDevices(new TrustedDevice[0],1);
        check(!Pcm4acBluetoothProbe.jpPending() && !Files.exists(probe),"deleted target");
        state("idle");p.refresh();
        System.out.println("PASS JP BT-first pairing, pending target, late AP, once, cancel, expiry, USB, deletion");
        Pcm4acBluetoothProbe.btState(0,1);
        Pcm4acBluetoothProbe.btState(2,1);
        state("idle");p.refresh();
        check(Pcm4acBluetoothProbe.jpFailed() && "off".equals(Pcm4acPairWindow.jpOwner()),"BT failure guard");
        check(!p.rows[PAIR].available && !Files.exists(probe),"no retry on BT failure");
        Pcm4acBluetoothProbe.btState(0,1);
        check(Pcm4acBluetoothProbe.jpFailed(),"hold until reboot");
        Files.delete(Pcm4acPairWindow.ACTIVE.toPath().resolveSibling("jp-bt-failed"));
        state("idle");p.refresh();
        System.out.println("PASS JP7 BT failure blocks pairing until restart");
        devices(p);
        check(Flags.KEYS.length==7 && Flags.DEFAULTS[5] && !Flags.DEFAULTS[6] && Flags.CHOICE_DEFAULTS[0]==1,"JP181 defaults");
        for(int i=0;i<Flags.KEYS.length;i++){
            click(p.rows[FLAG_ROW+i]);
            check(Pcm4acSettings.read(Flags.requestPath,256).contains(Flags.KEYS[i]+"="+(Flags.DEFAULTS[i]?"0":"1")),"switch "+i);
        }
        for(int c=0;c<2;c++)for(int i=0;i<4;i++){
            click(p.rows[c==0?WAIT:NAV_WAIT]);check(p.picker!=NO_PICKER && p.buttons[3].isVisible(),"wait picker");
            click(p.buttons[i]);
            check(Pcm4acSettings.read(Flags.requestPath,256).contains(Flags.CHOICE_KEYS[c]+"="+Flags.CHOICES[c][i]),"wait "+i);
        }
        click(p.rows[MODE]);touch(p);check(p.open && p.picker==NO_PICKER,"touch cancel");
        p.changed();touch(p);drain();
        check(!p.open && !p.isVisible() && p.stock.isVisible() && events==0,"stock restore");
        check(changes==1 && lastmode==54,"re-open changed MyScreen");
        check(new Text(Locale.TRADITIONAL_CHINESE).column==6 && new Text(Locale.GERMANY).column==1,"fallback locale");
        click(p.entry);check(p.open,"open for disconnect");
        p.disconnecting();drain();
        check(!p.open && !p.isVisible() && p.stock.isVisible() && events==0,"restore on disconnect");
        System.out.println("PASS JP CAR 600166 factory, native controls, 17 rows, database, touch/back, language and wait requests");
    }
}
