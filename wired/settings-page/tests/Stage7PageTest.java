package local.pcm4;
import java.lang.reflect.Field;
import com.elektrobit.hmi.widgets.core.*;
import de.audi.atip.hmi.event.KeyEvent;

/** Widget stubs exercise helper logic. Native layout/focus remain on-car tests. */
public final class Stage7PageTest {
    static void check(boolean good){if(!good)throw new AssertionError();}
    static ScreenWidget stock() {
        ScreenWidget root=new ScreenWidget();ListMenu list=new ListMenu(319,50,481,360);list.setWidgetName("listMenu");root.add(list);
        Widget image=new Widget(0,140,555,368);image.setWidgetName("carImage");root.add(image);
        Label title=new Label(0,0,400,48);title.setWidgetName("screenTitleLabel");
        title.setRenderer(new com.elektrobit.hmi.widgets.core.renderer.LabelRenderer(title));
        title.setText("Car settings");root.add(title);
        for(int i=0;i<4;i++){Button row=new Button(0,0,478,120);row.setWidgetName("stock-row-"+i);list.add(row);}return root;
    }
    static final class Dispatcher implements de.audi.atip.hmi.event.EventDispatcher {
        final java.util.ArrayList queue=new java.util.ArrayList();
        public synchronized de.esolutions.fw.util.commons.job.Job postEvent(de.audi.atip.hmi.event.ATIPEvent e){queue.add(e);return null;}
        synchronized void drain(){while(!queue.isEmpty())((de.audi.atip.hmi.event.ATIPEvent)queue.remove(0)).dispatch();}
    }
    static void asyncSave(ScreenWidget root,Stage7Page.Panel panel,Stage7Page.Entry entry)throws Exception {
        final java.util.Map values=new java.util.HashMap();values.put(Integer.valueOf(Stage6Settings.PROFILE_KEY),Integer.valueOf(Stage6Settings.TAG|36));
        final int[] writes={0};
        de.audi.atip.storage.IStorageAccess store=(de.audi.atip.storage.IStorageAccess)java.lang.reflect.Proxy.newProxyInstance(
            Stage7PageTest.class.getClassLoader(),new Class[]{de.audi.atip.storage.IStorageAccess.class},new java.lang.reflect.InvocationHandler(){
                public Object invoke(Object proxy,java.lang.reflect.Method method,Object[] args){
                    if(method.getName().equals("getInt")){Object v=values.get(args[1]);return v==null?args[2]:v;}
                    if(method.getName().equals("setInt")){values.put(args[1],args[2]);writes[0]++;return null;}
                    throw new AssertionError(method.getName());
                }});
        final java.util.concurrent.CountDownLatch entered=new java.util.concurrent.CountDownLatch(1),release=new java.util.concurrent.CountDownLatch(1);
        Stage6Settings.Flusher flush=new Stage6Settings.Flusher(){public void flush(){entered.countDown();try{release.await();}catch(InterruptedException e){throw new IllegalStateException();}}};
        java.io.File temp=java.io.File.createTempFile("pcm4-page-","");check(temp.delete()&&temp.mkdir());
        String base=temp.getPath()+"/";Stage6Settings.write(base+"stage6-db-enabled","full\n");
        Stage6Settings.Engine engine=new Stage6Settings.Engine(store,flush,base,base+"ram-",true);engine.boot();
        java.lang.reflect.Constructor ctor=Stage6Settings.class.getDeclaredConstructor(new Class[]{Stage6Settings.Engine.class});ctor.setAccessible(true);
        final Stage6Settings worker=(Stage6Settings)ctor.newInstance(new Object[]{engine});
        Field running=Stage6Settings.class.getDeclaredField("running");running.setAccessible(true);running.set(null,worker);
        final Dispatcher dispatcher=new Dispatcher();Widget.hmiService=new de.audi.atip.hmi.HMIService(){public de.audi.atip.hmi.event.EventDispatcher getEventDispatcher(){return dispatcher;}};
        Thread thread=new Thread(worker);thread.setDaemon(true);thread.start();
        try {
            entry.fireEvent();check(!panel.rows[0].tick.isChecked());panel.rows[0].fireEvent();
            check(entered.await(3,java.util.concurrent.TimeUnit.SECONDS));check(Stage6Settings.uiBusy());
            panel.rows[0].fireEvent();check(writes[0]==1);check(!panel.rows[0].tick.isChecked());
            release.countDown();long until=System.currentTimeMillis()+3000;
            while((Stage6Settings.uiBusy() || Stage6Settings.currentProfile()!=292)&&System.currentTimeMillis()<until)Thread.sleep(10);
            check(Stage6Settings.currentProfile()==292&&!Stage6Settings.uiBusy());
            check(!panel.rows[0].tick.isChecked()); // Worker must never touch widgets.
            dispatcher.drain();check(panel.rows[0].tick.isChecked());
            check(panel.rows[4].text.getText().contains("reconnect CarPlay"));
            panel.rows[0].fireEvent();until=System.currentTimeMillis()+3000;
            while((Stage6Settings.uiBusy() || Stage6Settings.currentProfile()!=36)&&System.currentTimeMillis()<until)Thread.sleep(10);
            dispatcher.drain();check(!panel.rows[0].tick.isChecked()&&writes[0]==2);
            Stage7Page.leaving(root);check(Stage7Page.find(root,"carImage").isVisible());
            Field listener=Stage6Settings.class.getDeclaredField("uiListener");listener.setAccessible(true);check(listener.get(null)==null);
            entry.fireEvent();panel.changed();Stage7Page.leaving(root);dispatcher.drain();check(!panel.open&&Stage7Page.find(root,"carImage").isVisible());
        }finally{
            release.countDown();Stage7Page.leaving(root);Stage6Settings.write(base+"stage6-db-enabled","off\n");thread.interrupt();thread.join(2000);check(!thread.isAlive());running.set(null,null);Widget.hmiService=null;
            java.io.File[] files=temp.listFiles();for(int i=0;i<files.length;i++)check(files[i].delete());check(temp.delete());
        }
    }
    static void localizedEntry(final java.util.Locale locale,String title)throws Throwable {
        localizedEntry(locale,title,null,null);
    }
    static void localizedEntry(final java.util.Locale locale,String title,String override,String saved)throws Throwable {
        Widget.framework=new de.audi.atip.base.IFrameworkAccess(){
            public de.audi.atip.start.ILastmodeHandler getLastmodeHandler(){return null;}
            public de.audi.atip.i18n.ILanguageManager getLanguageMgr() {
                return new de.audi.atip.i18n.ILanguageManager(){
                    public de.audi.atip.i18n.Language getCurrentLanguage(String component){
                        check("LANG_COMPONENT_HMI".equals(component));return new de.audi.atip.i18n.Language(locale);
                    }
                };
            }
        };
        try {
            ScreenWidget root=stock();
            Stage7Page.decorate(root,"add\n");
            ListMenu list=(ListMenu)Stage7Page.find(root,"listMenu");
            Stage7Page.Entry entry=(Stage7Page.Entry)list.getChildren().get(4);
            check(entry.getWidth()==478&&entry.getHeight()==120);
            VGroup column=(VGroup)entry.getChildren().get(0);
            HGroup line=(HGroup)column.getChildren().get(0);
            Label heading=(Label)line.getChildren().get(0);
            check(heading.getWidth()==438&&heading.getHeight()==48&&title.equals(heading.getText()));
            entry.fireEvent();
            check(title.equals(((Label)Stage7Page.find(root,"screenTitleLabel")).getText()));
            if(override!=null) {
                check(override.equals(entry.panel.rows[0].text.getText()));
                check(saved.equals(entry.panel.labels.result("Saved OFF - reconnect CarPlay to apply")));
            }
            Stage7Page.leaving(root);
        }finally{Widget.framework=null;}
    }
    public static void main(String[] args)throws Throwable {
        try {new Label(0,0,1,1).setText("before renderer");throw new AssertionError("missing OEM renderer failure");}
        catch(NullPointerException expected) { }
        localizedEntry(java.util.Locale.SIMPLIFIED_CHINESE,"CarPlay 设置");
        localizedEntry(java.util.Locale.TRADITIONAL_CHINESE,"CarPlay 設定");
        localizedEntry(java.util.Locale.US,"CarPlay settings");
        localizedEntry(new java.util.Locale("de","AT"),"CarPlay-Einstellungen",
                       "CarPlay im Kombiinstrument","Deaktiviert. CarPlay neu verbinden.");
        localizedEntry(java.util.Locale.FRANCE,"Réglages CarPlay",
                       "CarPlay au combiné","Désactivé. Reconnectez CarPlay.");
        localizedEntry(java.util.Locale.ITALY,"Impostazioni CarPlay",
                       "CarPlay nel quadro strumenti","Disattivato. Ricollega CarPlay.");
        localizedEntry(new java.util.Locale("es","ES"),"Ajustes de CarPlay",
                       "CarPlay en el cuadro de instrumentos","Desactivado. Vuelve a conectar CarPlay.");
        localizedEntry(new java.util.Locale("ru","RU"),"Настройки CarPlay",
                       "CarPlay на приборной панели","Выключено. Переподключите CarPlay.");
        localizedEntry(new java.util.Locale("ru",""),"Настройки CarPlay",
                       "CarPlay на приборной панели","Выключено. Переподключите CarPlay.");
        localizedEntry(new java.util.Locale("ru","KZ"),"Настройки CarPlay",
                       "CarPlay на приборной панели","Выключено. Переподключите CarPlay.");
        check("Не удалось сохранить".equals(new Stage7Page.Text(new java.util.Locale("ru","RU")).result("ERROR write")));
        check("ERROR write".equals(new Stage7Page.Text(java.util.Locale.US).result("ERROR write")));
        localizedEntry(new java.util.Locale("nl","NL"),"CarPlay settings",
                       "Cluster CarPlay override","Saved OFF - reconnect CarPlay to apply");
        ScreenWidget root=stock();ListMenu list=(ListMenu)Stage7Page.find(root,"listMenu");
        check(Stage7Page.decorate(root,"off\n")==root&&list.getChildren().size()==4);
        check(Stage7Page.decorate(root,"test\n")==root&&list.getChildren().size()==4&&root.getChildren().size()==3);
        check(Stage7Page.decorate(root,"add\n")==root&&list.getChildren().size()==5&&root.getChildren().size()==4);
        Stage7Page.Panel panel=(Stage7Page.Panel)Stage7Page.find(root,"pcm4-stage7-panel");
        check(panel!=null&&!panel.isVisible()&&panel.getX()==22&&panel.getWidth()==756);
        check(panel.rows[0].tick.getRenderer() instanceof com.elektrobit.hmi.widgets.core.renderer.CheckBoxRenderer);
        Stage7Page.decorate(root,"add\n");check(list.getChildren().size()==5&&root.getChildren().size()==4);
        Stage7Page.Entry entry=(Stage7Page.Entry)list.getChildren().get(4);entry.fireEvent();
        check(panel.open&&panel.isVisible()&&!list.isVisible()&&Widget.focus==panel);
        check(!Stage7Page.find(root,"carImage").isVisible());
        check(((Label)Stage7Page.find(root,"screenTitleLabel")).getText().equals("CarPlay settings"));
        Field profile=Stage6Settings.class.getDeclaredField("uiProfile");profile.setAccessible(true);
        for(int p=0;p<512;p++)if(Stage6Settings.valid(p)) {
            profile.setInt(null,p);panel.refresh();
            check(panel.rows[0].tick.isChecked()==((p&256)!=0));
            check(panel.rows[2].tick.isChecked()==((p&12)==4));
            check(panel.rows[3].tick.isChecked()==((p&48)==16));
            check(panel.rows[1].text.getText().contains((p&3)==1?"Map only":(p&3)==2?"Instructions only":"Map + instructions"));
        }
        profile.setInt(null,256);panel.rows[0].fireEvent();check(Stage6Settings.currentProfile()==256);
        check(panel.rows[4].text.getText().contains("unavailable"));
        KeyEvent other=new KeyEvent(1);check(!Stage7Page.back(root,other,false)&&!other.consumed&&panel.open);
        KeyEvent popup=new KeyEvent(15);popup.consume();check(!Stage7Page.back(root,popup,true)&&panel.open);
        KeyEvent back=new KeyEvent(15);check(Stage7Page.back(root,back,false)&&back.consumed&&panel.open);
        check(Stage7Page.back(root,new KeyEvent(15),true)&&!panel.open&&list.isVisible()&&Widget.focus==list);
        check(((Label)Stage7Page.find(root,"screenTitleLabel")).getText().equals("Car settings"));
        check(!Stage7Page.back(root,new KeyEvent(15),true));
        // Simulate leaving with the second row at the top of the viewport.
        for(int i=0;i<panel.rows.length;i++)panel.rows[i].setY((i-1)*72);
        entry.fireEvent();
        check(panel.open&&panel.rows[0].getY()==0);
        for(int i=1;i<panel.rows.length;i++)
            check(panel.rows[i].getY()>=panel.rows[i-1].getY()+panel.rows[i-1].getHeight());
        check(Stage7Page.back(root,new KeyEvent(41),true)&&!panel.open);
        entry.fireEvent();Stage7Page.leaving(root);check(!panel.open&&list.isVisible());
        ScreenWidget bad=stock();Widget.failName="pcm4-stage7-row--1";
        try {Stage7Page.decorate(bad,"add\n");throw new AssertionError();}catch(IllegalStateException expected){}finally{Widget.failName=null;}
        check(bad.getChildren().size()==3&&Stage7Page.find(bad,"pcm4-stage7-panel")==null);
        ScreenWidget live=stock();live.setInited(true);Stage7Page.decorate(live,"add\n");check(live.getChildren().size()==3);
        asyncSave(root,panel,entry);
        System.out.println("PASS: Stage7 re-entry after scrolling, construction-only isolation, duplicate prevention, attach rollback, native checkbox state/all 216 profiles, wide layout, vehicle-image restoration, actual asynchronous UI save/dispatch, unavailable DB honesty, local page focus, both Back keys, stock title and disconnect restoration (widget stubs; OEM rendering untested)");
    }
}
