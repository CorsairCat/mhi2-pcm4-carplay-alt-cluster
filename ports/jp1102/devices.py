"""Extend the three existing JP listeners only in the POG24 build."""
def inject(name,src,replace):
    extra=''
    if name=='Pcm4acBluetoothProbe':
        src=replace(src,'INSTANCE.onSince = -1;', """if(valid==1 && state==2 && INSTANCE.onSince>=0 && ACTIVE.isFile()){
                        try{new File(ACTIVE.getParent(),"jp-bt-failed").createNewFile();}catch(Throwable unavailable){}
                    }
                    INSTANCE.onSince = -1; jpTrusted = null;""")
        src=replace(src,'public static synchronized void trustedDevices(TrustedDevice[] devices, int valid) {',
                    '''public static synchronized void trustedDevices(TrustedDevice[] devices, int valid) {
        try {jpTrusted = valid==1 ? snapshot(devices) : null;}
        catch(Throwable ignored){jpTrusted=null;}''')
        extra='''
    // New array and immutable strings for each valid DSI event. No device
    // objects escape the callback and no local file ever stores the names.
    private static volatile String[][] jpTrusted;
    private static String[][] snapshot(TrustedDevice[] list){
        if(list==null || list.length>64)return null;
        String[][] copy=new String[list.length][3];
        for(int i=0;i<list.length;i++){
            TrustedDevice d=list[i];
            if(d==null || (copy[i][0]=address(d.deviceAddress))==null)return null;
            for(int j=0;j<i;j++)if(copy[j][0].equals(copy[i][0]))return null;
            copy[i][1]=d.deviceName;
            copy[i][2]=d.deviceAddress;
        }
        return copy;
    }
    static String[][] roster(){
        synchronized(INSTANCE){return INSTANCE.onSince<0?null:jpTrusted;}
    }
    static boolean canForget(){
        synchronized(INSTANCE){return INSTANCE.settled(System.currentTimeMillis()) && jpTrusted!=null;}
    }
'''
        src=replace(src,"public final class Pcm4acBluetoothProbe {","public final class Pcm4acBluetoothProbe implements Runnable {")
        from pathlib import Path
        extra+=(Path(__file__).parent/'JPPending.java.in').read_text()
        src=replace(src,'static void pairConnected(long now)', 'static synchronized void pairConnected(long now)')
        src=src.replace('!ACTIVE.isFile() || RESETTING.exists()', 'jpFailed() || !ACTIVE.isFile() || RESETTING.exists()')
        src=replace(src,'            int seq;', """            if(jpDefer(active,now,true))return;
            int seq;""")
        src=replace(src,'            Event event = INSTANCE.observe(devices, now);', """            Event event = INSTANCE.observe(devices, now);
            if(jpTarget!=null && !jpSamePhone())jpCancel();""")
        src=replace(src,'            if (event == null || !enabled()) return;', """            if (event == null || !enabled()) return;
            if(pair && jpDefer(event.address,now,!"new bond".equals(event.reason)))return;
            if(!pair && jpPending())return;""")
        src=replace(src,'            if (enabled()) log(now, "Bluetooth state=',"""            if(valid!=1 || state!=0)jpCancel();
            if (enabled()) log(now, "Bluetooth state=""")
        src=replace(src,'catch(Throwable ignored){jpTrusted=null;}', 'catch(Throwable ignored){jpTrusted=null;} if(jpTrusted==null)jpCancel();')
    elif name=='Pcm4acPairWindow':
        src=replace(src,'            if (stop) INSTANCE.close(STOPPED,', """            if(Pcm4acBluetoothProbe.jpPending()){
                Pcm4acBluetoothProbe.jpCancel();
                if(!stop){INSTANCE.notifyPage();return;}
            }
            if (stop) INSTANCE.close(STOPPED,""")
        src=replace(src,'        if (starts) close(CARPLAY,',"""        if(starts)Pcm4acBluetoothProbe.jpCancel();
        if (starts) close(CARPLAY,""")
        src=replace(src,'if (bluetooth == null) return "Bluetooth service not known yet";',
            '''if (bluetooth == null) return "Bluetooth service not known yet";
        String owner=jpOwner();\n        if (!"idle".equals(owner) && !"offline".equals(owner)) return "CarPlay service occupied";''')
        src=replace(src,'if (extended) {','''if (extended) {
            if (blocked()!=null) return false;''')
        extra='''
    // active selects a boot mode. Only a current daemon receipt authorizes
    // discovery. The page and voice-key listener share this same test.
    static String jpOwner(){
        String owner=jpRawOwner();
        if("off".equals(owner))return owner;
        boolean lost=new File(ACTIVE.getParent(),"jp18-control-lost").isFile();
        if(lost || "offline".equals(owner)){
            if(Pcm4acWirelessFix.jp191Phone()!=null)return "native";
            if(lost)return "recovering";
        }
        return owner;
    }
    static String jpRawOwner(){
        java.io.FileInputStream in=null;
        try{
            if(Pcm4acBluetoothProbe.jpFailed())return "off";
            if(!enabled() || !ACTIVE.isFile() || RESETTING.exists())return "off";
            File state=new File(ACTIVE.getParent(),"jp-state");
            if(!state.isFile() || state.length()>1600)return "offline";
            in=new java.io.FileInputStream(state);
            byte[] data=new byte[1601];
            int n=0,count;
            while(n<data.length && (count=in.read(data,n,data.length-n))>0)n+=count;
            if(n==data.length)return "offline";
            java.util.StringTokenizer parts=new java.util.StringTokenizer(new String(data,0,n,"US-ASCII"));
            String token=parts.nextToken();
            int p=token.indexOf('-'),q=token.indexOf('-',p+1);
            if(p<1 || q<=p+1 || token.length()>59 || q==token.length()-1)return "offline";
            for(int i=0;i<token.length();i++)if(i!=p && i!=q && (token.charAt(i)<'0'||token.charAt(i)>'9'))return "offline";
            long age=System.currentTimeMillis()-Long.parseLong(token.substring(0,p));
            if(age>=0 && age<4000 && parts.countTokens()<=65)return parts.nextToken();
        }catch(Exception unavailable){}finally{if(in!=null)try{in.close();}catch(IOException ignored){}}
        return "offline";
    }
    static boolean removeOne(String address,String raw){
        DSIBluetooth bt;
        synchronized(INSTANCE){bt=INSTANCE.bluetooth;if(bt==null || INSTANCE.open)return false;}
        String[][] devices=Pcm4acBluetoothProbe.roster();
        if(devices==null || !Pcm4acBluetoothProbe.canForget())return false;
        for(int i=0;i<devices.length;i++){
            if(address.equals(devices[i][0]) && raw.equals(devices[i][2])){
                bt.requestRemoveAuthentication(raw);
                return true;
            }
        }
        return false;
    }
'''
    elif name=='Pcm4acWirelessFix':
        # Signal the actual stock decision even when SI has not started yet.
        # A discovery, tap, elapsed timer or missing state is not an acceptance.
        src=replace(src,'            if (now == null || machine == null) {\n                note("activate: no live SI session, stock Connecting");','''            TMDevice device = control.getTmDevice();
            TMDevice.UserAcceptState choice = device.userAcceptState();
            if (choice != null && choice.is(TMDevice.UserAcceptState.DISCLAIMER_ACCEPTED)) {
                note("JP9 accepted before SI check");
                answered(control,"stock acceptance");
            } else if (asking.containsKey(device.getUniqueID().address)) {
                note("JP9 pending decision at activate");
                return false;
            }
            if (now == null || machine == null) {
                note("activate: no live SI session, stock Connecting");''')
        src=replace(src,'            asking.put(address, new Long(System.currentTimeMillis()));','''            if (!asking.containsKey(address)) {
                asking.put(address, new Long(System.currentTimeMillis()));
            } else {
                note("JP9 same pending device rediscovered");
                return false; // original handler checks if the dialog is already visible
            }''')
        src=replace(src,'            if (refused(control.getTmDevice())) refuse(control.getTmDevice());',
            '''            if (refused(control.getTmDevice())) {
                note("JP9 decision refused");
                refuse(control.getTmDevice());
            } else note("JP9 device deactivated");''')
        extra='''
    public static long jpConnectingTimeout(long stock, TMDeviceControl control){
        try {
            if(stock==14000L && isWireless(control)){
                note("JP9 connecting window 65000 ms");
                return 65000L;
            }
        } catch(Throwable unavailable) {}
        return stock;
    }

    // Stock exit cancels message 12. Use a single chain on the same SM. No
    // cross-thread sends, extra timers, deactivateDevice or fabricated consent.
    private static volatile long jpUsbSince;
    private static final Hashtable jpClocks=new Hashtable();
    private static final Hashtable jp22Controls=new Hashtable();
    private static String jp22Target;
    public static void jpDone(TMDeviceControl control){
        if(control!=null){jpClocks.remove(control);jp22Controls.remove(control);}
    }
    static synchronized void jpDevices(Device[] devices,int valid){
        String target=null;
        int count=0;
        jp191Wlan=null;
        String sole=null;
        boolean blocked=valid!=1 || devices==null;
        if(valid==1 && devices!=null)for(int i=0;i<devices.length;i++){
            Device d=devices[i];
            if(d==null || d.connectionType==1)blocked=true;
            if(d!=null && d.connectionType==WLAN && (d.connectionMethod&CARPLAY_METHODS)!=0){
                if(sole!=null || d.deviceAddress==null)blocked=true;
                sole=d.deviceAddress;
            }
            if(d!=null && d.connectionType==1 && (d.connectionMethod&4)!=0){
                count++;target=d.deviceAddress;
            }
        }
        // Preserve the wireless timer. Fence only the USB extension,
        // including A -> B -> A during one clock tick on the same port.
        if(count!=1 || target==null || target.length()==0)target=null;
        if(target==null || !target.equals(jp22Target))jp22Controls.clear();
        jp22Target=target;
        if(!blocked)jp191Wlan=sole;
        if(count!=1)jpUsbSince=0;
        else if(jpUsbSince==0)jpUsbSince=System.currentTimeMillis();
    }
    public static synchronized long jpFirstDelay(long stock,StateMachine machine,TMDeviceControl control){
        long delay=jpConnectingTimeout(stock,control);
        if(machine==null || stock!=14000L)return delay;
        if(delay!=65000L){
            try{
                jpDone(control);
                TMDevice original=control.getTmDevice();
                String node=jp21Node(original);
                if(node!=null && jp22Target!=null && jp22Target.equals(original.getUniqueID().address)
                    && jpUsbSince>0 && jpClocks.size()<MAX_ADDRESSES){
                    jp22Controls.put(control,original);
                    jpClocks.put(control,new long[]{System.currentTimeMillis(),0,jpUsbSince,node.charAt(3)});
                    note("JP22 usb stage=1 elapsed=0");
                }
            }catch(Throwable unavailable){jpDone(control);}
            return delay;
        }
        if(jpClocks.size()>=MAX_ADDRESSES)return delay;
        jpClocks.put(control,new long[]{System.currentTimeMillis(),0});
        return 2500L;
    }
    static long jp22Grace(long age,long poll,long original,long discovered,int index,String node){
        if(age<13500L || age>=25000L || poll>=6 || original<=0 || original!=discovered ||
           node==null || node.length()!=4 || node.charAt(3)!=index)return 0;
        return Math.min(2000L,25000L-age);
    }
    static long jpNext(long elapsed,long stable,boolean allowed,int polls){
        if(elapsed<0 || elapsed>=65000L || polls>=26)return 0L;
        if(allowed && stable>=2000L)return -1L;
        return Math.min(2500L,65000L-elapsed);
    }
    public static synchronized boolean jpWait(StateMachine machine,TMDeviceControl c,String tag){
        try {
            if(c==null || !"CONNECTING_TIMEOUT".equals(tag))return false;
            long[] clock=(long[])jpClocks.get(c);
            if(clock==null)return false;
            long now=System.currentTimeMillis(),since=jpUsbSince;
            if(clock.length==4){
                long age=now-clock[0];
                TMDevice current=c.getTmDevice();
                long grace=jp22Grace(age,clock[1]++,clock[2],since,(int)clock[3],jp21Node(current));
                if(grace>0 && jp22Controls.get(c)==current && jp22Target!=null
                    && jp22Target.equals(current.getUniqueID().address) && live.isEmpty() && !awaitingUser(c) && asking.isEmpty()
                    && !new File(jp18Dir+"jp-request").exists()){
                    machine.sendMessageDelayed(12,tag,grace);
                    note("JP22 usb stage=2 elapsed="+age);
                    return true;
                }
                jpDone(c);
                note("JP22 usb stage=3 elapsed="+age);
                return false;
            }
            boolean allowed=since>0 && isWireless(c) && live.isEmpty()
                && !awaitingUser(c) && asking.isEmpty();
            long next=jpNext(now-clock[0],since>0?now-since:0,allowed,(int)++clock[1]);
            if(next>0){
                machine.sendMessageDelayed(12,tag,next);
                return true;
            }
            jpDone(c);
            if(next<0)note("JP13 yield pending WLAN to USB");
        } catch(Throwable unavailable){jpDone(c);}
        return false;
    }

    // Require a single live WLAN CarPlay control and the same SI owner. USB,
    // stale controls and ambiguous owners cannot reach deactivateDevice().
    static TMDeviceControl livePhone(String key){
        String target=macKey(key);
        if(target==null)return null;
        synchronized(live){
            if(live.size()!=1)return null;
            TMDeviceControl c=(TMDeviceControl)live.keys().nextElement();
            if(!isWireless(c))return null;
            String address=c.getTmDevice().getUniqueID().address;
            return isListed(address) && target.equals(macKey(address))?c:null;
        }
    }
    static boolean disconnectOne(String key){
        TMDeviceControl c=livePhone(key);
        if(c==null)return false;
        c.deactivateDevice();
        return true;
    }
'''
    else:
        return src
    if not src.rstrip().endswith('}'):raise ValueError(name)
    return src.rstrip()[:-1]+extra+'}\n'
