#!/usr/bin/env python3
"""JP POG24 MU1102 only. Offline Java 1.4 add-on experiment, never an installer."""
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import tempfile
import zipfile

S = Path(__file__).resolve().parent
A = S.parents[1]
P = Path(os.environ['JP1102_LAB']).resolve()
if P == A or A in P.parents:
    raise ValueError('Use a private JP1102_LAB outside the checkout')
H = A/'wireless-us/hmi'
J = P/'.tools/jxe2jar'
JD = Path(os.environ.get('JDK8_HOME', J/'jvms/zulu8.78.0.19-ca-jdk8.0.412-macosx_aarch64/zulu-8.jdk/Contents/Home'))
STOCK = P/'private/stock.jar'
OSGI = str(J/'libs/*')
ASM = str(J/'tools/uninline/lib/*')+':'+str(P/'.tools/asm-util-9.7.jar')
PINS = json.loads((S/'classes.json').read_text())
CLASS_SET = '3b4c7b6864b117a0b5b9fa1f8c30bb33eb6bd3c7637ce3b29b36308b70fb33e4'
JXE = '2a3b1fdcc07f68a1d56d1c9acdc31d31021d49bf20d73ccc743e4229d7c8e4c0'

def check_inputs():
    STOCK.parent.mkdir(mode=0o700, parents=True, exist_ok=True)
    jxe = Path(os.environ['JP1102_JXE'])
    if hashlib.sha256(jxe.read_bytes()).hexdigest() != JXE:
        raise ValueError('Different lsd.jxe')
    if not STOCK.exists():
        with tempfile.TemporaryDirectory(dir=STOCK.parent) as tmp:
            out = Path(tmp)/'stock.jar'
            import sys
            subprocess.run([sys.executable,'-B',J/'src/jxe2jar.py',jxe,out],check=True,stdout=subprocess.DEVNULL)
            out.replace(STOCK)
    c = hashlib.sha256()
    with zipfile.ZipFile(STOCK) as z:
        config=json.loads(z.read('resources/hmi_startup.json'))
        apps={v['name']:v for v in config['components']}
        if (config['build_configuration']!='MIB2_PGen2_High_JP' or
            [apps[n]['lastmode'] for n in ('Car','TerminalMode','MyScreen')]!=[7,43,54] or
            [apps[n]['lastmode_audio'] for n in ('Tuner','TerminalModeAudio')]!=[1,48]):
            raise ValueError('JP startup application mapping changed')
        for name in sorted(z.namelist()):
            if name.endswith('.class'):
                c.update(name.encode()+b'\0'+hashlib.sha256(z.read(name)).digest())
        if c.hexdigest() != CLASS_SET:
            raise ValueError('Converted classes do not match JP P1102')
        for name,expected in PINS.items():
            if hashlib.sha256(z.read(name+'.class')).hexdigest()!=expected:
                raise ValueError(name)

def pin(short):
    value, = [v for k,v in PINS.items() if k.endswith('/'+short)]
    return value

def replace_once(src, old, new):
    if src.count(old) != 1:
        raise ValueError('Unexpected upstream source around '+old)
    return src.replace(old,new)

# Preserve ASM structural checks, only change the JP class identities and the
# three verified outer instance accessors. PatchSmi.checkChain checks their
# exact owner, descriptor and this$N field before emitting any bytecode.
def tool_source(name):
    src = {'PatchPorsche': A/'hmi/tools/PatchPorsche.java',
           'PatchSettings': H/'base/PatchSettings.java'}.get(name,H/(name+'.java')).read_text()
    if name=='PatchSmi':
        tm='de/audi/app/terminalmode/'
        anchor="        for (Map.Entry<MethodNode, InsnList> code : entry.entrySet())"
        src=replace_once(src,anchor,(S/'JPRecovery.asm.in').read_text()+anchor)
        base={'': '', 'TM':tm, 'STATE':tm+'device/TMDeviceControl$SM$BaseState$'}
        def target(m):
            return m[0][:-64]+PINS[base[m[1] or '']+m[2]]
        src,n=re.subn(r'target\((?:(TM|STATE) \+ )?"([^"]+)",\s*"[a-f0-9]{64}',target,src)
        if n!=17: raise ValueError('PatchSmi target count')
        # JP inherits disconnect handling. No local body exists for this
        # log-only callback. Do not override the inherited OEM behavior.
        src=replace_once(src,',\n            new Hook("connectionStateDisconnected", "()V", "ReadyForConnect.connectionStateDisconnected")','')
        for before,after in [(2200,1700),(3600,3200),(3000,2600)]:
            src=replace_once(src,'access$'+str(before),'access$'+str(after))
        # JP Connecting has an independent 14 s timer, before ActivatingSubsystem.
        # Use the stock outer instance chain and the same structural checks as
        # the original activation timer. Only the WLAN control gets extra time.
        src=replace_once(src,'        target(STATE + "DiscoveredState$Busy$SubsystemActive$ActivatingSubsystem",',
            '        target(STATE + "DiscoveredState$Busy$Connecting", "' +
            PINS[base['STATE']+'DiscoveredState$Busy$Connecting'] +
            '", new Hook("enter", MESSAGE, "fix-jp-connect"), new Hook("timeout", "(Ljava/lang/String;)V", "JP9.connecting.timeout"), new Hook("exit", MESSAGE, "JP9.connecting.exit"));\n'
            '        target(STATE + "DiscoveredState$Busy$SubsystemActive$ActivatingSubsystem",')
        src=replace_once(src,'new Hook("readyForActivation", "(" + DEVICE + ")V", "fix-popup"));',
            '''new Hook("readyForActivation", "(" + DEVICE + ")V", "fix-popup"),
            new Hook("requestUserDecision", "(" + DEVICE + ")V", "JP9.decision"),
            new Hook("setDisclaimerDevice", "(" + DEVICE + ")V", "JP9.disclaimer.target"),
            new Hook("hideScreen", "(Ljava/lang/String;)V", "JP9.popup.hide"));''')
        src=replace_once(src,'            } else if (hook.kind.equals("fix-activation-timeout")) {',
            '''            } else if (hook.kind.equals("fix-jp-connect")) {
                routeConnectingTimeout(name, target);
            } else if (hook.kind.equals("fix-activation-timeout")) {''')
        i=src.index('    private static InsnList activatingControl()')
        k=src.index('    /** Each accessor',i)
        body=src[i:k].replace('activatingControl','connectingControl').replace(
            'ACTIVATING, "this$5", "L" + ACTIVE','BUSY + "$Connecting", "this$4", "L" + BUSY')
        body=replace_once(body,'for (String[] link : ACTIVATING_CHAIN) {','{ String[] link = ACTIVATING_CHAIN[1];')
        body=body.replace('ACTIVATING_SUBSYSTEM_TIMEOUT','CONNECTING_TIMEOUT').replace(
            'routeActivationTimeout','routeConnectingTimeout').replace('10000L','14000L').replace(
            '"activationTimeout"','"jpConnectingTimeout"').replace('10 s','14 s').replace('one activation timeout','one connection timeout')
        # Keep a copy of the stock state machine immediately before its final
        # outer getter. Both paths use the original timeout id and exit cleanup.
        body=replace_once(body,'for (String[] link : CHAIN) {','''for (String[] link : CHAIN) {
            if (link[0].equals(SM)) code.add(new InsnNode(DUP));''')
        body=replace_once(body,'"jpConnectingTimeout", "(J" + CONTROL + ")J"',
            '"jpFirstDelay", "(J" + MACHINE + CONTROL + ")J"')
        body=replace_once(body,'InsnList code = connectingControl();','''AbstractInsnNode id = previous.getPrevious();
            if (!(id instanceof IntInsnNode) || ((IntInsnNode)id).operand != 12)
                throw new IllegalArgumentException("JP timeout number");
            InsnList code = connectingControl();''')
        src=src[:k]+body+src[k:]
        src=replace_once(src,'entry.get(target).add(call(hook));', '''if ("JP9.connecting.timeout".equals(hook.kind)) {
                    InsnList probe=connectingControl();
                    probe.add(new VarInsnNode(ALOAD, 1));
                    probe.add(new MethodInsnNode(INVOKESTATIC,FIX,"jpWait",
                        "(" + MACHINE + CONTROL + "Ljava/lang/String;)Z",false));
                    LabelNode finish=new LabelNode();
                    probe.add(new JumpInsnNode(IFEQ,finish));
                    probe.add(new InsnNode(RETURN));
                    probe.add(finish);
                    entry.get(target).add(probe);
                } else if ("JP9.connecting.exit".equals(hook.kind)) {
                    InsnList end=connectingControl();
                    end.add(new MethodInsnNode(INVOKESTATIC,FIX,"jpDone","(" + CONTROL + ")V",false));
                    end.add(new InsnNode(POP));
                    entry.get(target).add(end);
                }
                entry.get(target).add(call(hook));''')
    if name=='PatchPorsche':
        src=replace_once(src,'porsche/DisplayManagerMIB2PorscheHigh','DisplayManagerMIB2High')
        src=replace_once(src,'PCM4_MU1476_PROJECTION_PATCH','PCM41_JP1102_PROJECTION_PATCH')
    if name=='PatchClusterZoom':
        # Stock setMapScale checks the JP auto-zoom sysconst, preserving its value.
        src=replace_once(src,'"SIPUSH 4445"','"SIPUSH 5955"')
        src=replace_once(src,'static final String[][] COMBI_SHA = {',
            'static final String[][] COMBI_SHA = {\n        { "jp1102", "'+pin('CombiBAPListener')+'" },')
    inputs={
        'PatchPorsche':[('551aab85','DisplayManagerMIB2High')],
        'PatchBootAudio':[('b68f9737','LastmodeHandler'),('86c4f9e4','TMDeviceControl')],
        'PatchTel':[('6fb9e158','TelTerminalModeHandler')],
        'PatchNp':[('4bb55a77','AbstractAppConnectorAudio'),('3a8944c0','AudioApplicationInFocusHandler')],
        'PatchSrc':[('7e91fb93','SourceController')]}
    for prefix,cls in inputs.get(name,[]):
        old,=re.findall(prefix+r'[0-9a-f]{56}',src)
        src=replace_once(src,old,pin(cls))
    # Host patch tools normally use JDK 17. Build them on the same Java 8
    # toolchain as the target helpers without changing their verifier logic.
    return src.replace('List.of(', 'java.util.Arrays.asList(').replace('return stream.readAllBytes();',
        'java.io.ByteArrayOutputStream out = new java.io.ByteArrayOutputStream(); '
        'byte[] buf = new byte[8192]; int n; while ((n=stream.read(buf))!=-1) out.write(buf,0,n); return out.toByteArray();')

def run(*cmd):
    subprocess.run([str(x) for x in cmd],check=True)

def bridge_source():
    src=(A/'hmi/src/local/pcm4/ProjectionBridge.java').read_text()
    # Opt-in test context only. Do not replace Porsche's own context 76.
    src=replace_once(src,'context > 255 && context <= 65535','context == 900')
    src=replace_once(src,'context >= 72 && context <= 77','context == 72')
    if src.count('new int[] {60}')!=2:
        raise ValueError('Unexpected number of displayable declarations')
    src=src.replace('new int[] {60}','new int[] {58}')
    src=replace_once(src,'if (DISABLE.exists()) {','if (DISABLE.exists() || jpPaused()) {')
    src=replace_once(src,'    private static boolean freshMarker() {',r'''
    static String levelPath="/tmp/hook_level";
    private static boolean jpPaused() {
        FileInputStream input=null;
        try {
            File f=new File(levelPath);
            if (!f.isFile()) return false;
            input=new FileInputStream(f);
            if (input.read()!='0') return false;
            int c=input.read();
            if (c<0) return true;
            if (c=='\r') c=input.read();
            return c=='\n' && input.read()<0;
        } catch(Exception unavailable) {return false;}
        finally {if(input!=null)try{input.close();}catch(Exception ignored){}}
    }
    private static boolean freshMarker() {''')
    src=replace_once(src,'    public static DisplayContext[] contexts(','''
    private static boolean singleLayer(DisplayContext[] stock,int id,int layer) {
        if (stock.length<=id || stock[id]==null || stock[id].getId()!=id) return false;
        int[] layers=stock[id].getDisplayableList();
        return layers!=null && layers.length==1 && layers[0]==layer;
    }
    public static DisplayContext[] contexts(''')
    src=replace_once(src,'if (CONTEXT < 0 || stock == null || stopped) return stock;', '''
        if (CONTEXT < 0 || stopped) return stock;
        if (stock==null || !singleLayer(stock,72,33) || !singleLayer(stock,76,58)) {
            stopped=true; ready=false; return stock;
        }'''.strip())
    return src

def gate_source(src):
    # The PGen2 interface also declares the route-abort callback.
    src=replace_once(src,'    public void updateRGStatus(int a) {','''
    public void updateRGAborted() { if (!drop()) real.updateRGAborted(); }
    public void updateRGStatus(int a) {''')
    return src

def build(tmp):
    def javac(folder,cp,*sources,legacy=False):
        dest=tmp/folder
        dest.mkdir(exist_ok=True)
        run(JD/'bin/javac','-encoding','UTF-8','-nowarn','-proc:none',
            *(['-source','1.4','-target','1.4'] if legacy else []),'-cp',cp,'-d',dest,*sources)
    def patch(cls,*args):
        run(JD/'bin/java','-Xverify:all','-cp',f'{tmp}/tools:{ASM}',cls,*args)
    from page import page_sources
    page_sources(H,S,tmp,pin("CarScreenFactory"))
    names='PatchNavi PatchBluetooth PatchSmi PatchVehicle PatchClusterTbt PatchClusterZoom PatchPorsche PatchSettings PatchBootAudio PatchTel PatchSrc PatchNp PatchActivating'.split()
    for name in names:
        (tmp/(name+'.java')).write_text(tool_source(name))
    javac('tools',ASM,*sorted(tmp.glob('Patch*.java')),S/'Kombi.java')
    classes=tmp/'helpers'
    cp=f'{STOCK}:{OSGI}'
    patch('PatchVehicle','adapters',STOCK,classes)
    (tmp/'ProjectionBridge.java').write_text(bridge_source())
    javac('bridge',cp,tmp/'ProjectionBridge.java',legacy=True)
    javac('settings',cp,H/'base/Pcm4acSettings.java',H/'base/de/audi/tghu/storage/Pcm4acFlush.java',legacy=True)
    helpers='Pcm4acNaviGuard Pcm4acSmiProbe Pcm4acWirelessFix Pcm4acBluetoothProbe Pcm4acPairWindow Pcm4acVehicleMotion Pcm4acVehicleData Pcm4acClusterSource Pcm4acBootAudio ClusterZoom TbtRoute TbtOutput TbtMapper TbtGate ClusterTbt'.split()
    # JP's BAP interface has a route-abort notification. Keep it with the
    # other route events, so a cancelled OEM route cannot clear phone guidance.
    sources=[]
    for name in helpers:
        path=H/(name+'.java')
        if name=='TbtGate':
            text=gate_source(path.read_text())
            path=tmp/path.name
            path.write_text(text)
        if name=='ClusterTbt':
            text=replace_once(path.read_text(),'    static boolean enabled() {',
                (S/'JPGuidance.java.in').read_text()+'\n    static boolean enabled() {\n        if (jpOff()) return false;')
            text=replace_once(text,'int ep = nextEpoch();','int ep = nextEpoch();\n        resetArrival();')
            text=replace_once(text,'                submit(o, ep);','''                arrival(o,System.currentTimeMillis(),ep);
                submit(o, ep);''')
            text=replace_once(text,'        while (off < len) {','''        while (off < len) {
            if (jpOff()) return 1;
            checkArrival(System.currentTimeMillis());''')
            text=replace_once(text,'            log("apply failed " + t.getClass().getName());','''            log("apply failed " + t.getClass().getName());
            if (g.owned()) try { releaseGate(g,"service-error"); } catch (Throwable ignored) { }''')
            path=tmp/path.name
            path.write_text(text)
        if name=='Pcm4acSmiProbe':
            text=replace_once(path.read_text(),'+ " cancelled=" + sync.isSyncCancelled() ', '')
            text=replace_once(text,'            wlanDevices(devices);',
                '            Pcm4acWirelessFix.jpDevices(devices, valid);\n            wlanDevices(devices);')
            path=tmp/path.name
            path.write_text(text)
        if name=='Pcm4acBootAudio':
            text=replace_once(path.read_text(),'static final int HOME = 40;', 'static final int HOME = 54;')
            path=tmp/path.name
            path.write_text(text.replace('Home (40)','MyScreen (54)'))
        if name in ('Pcm4acBluetoothProbe','Pcm4acPairWindow','Pcm4acWirelessFix'):
            import devices
            body=devices.inject(name,path.read_text(),replace_once)
            if name=='Pcm4acWirelessFix':
                body=replace_once(body,'public final class Pcm4acWirelessFix {','public final class Pcm4acWirelessFix implements Runnable {')
                body=body[:body.rindex('}')]+(S/'JPRecovery.java.in').read_text()+'}\n'
            path=tmp/path.name
            path.write_text(body)
        sources.append(path)
    javac('helpers',f'{tmp}/bridge:{classes}:{cp}',*sources,legacy=True)
    javac('page',f'{tmp}/settings:{classes}:{cp}',tmp/'Pcm4acPage.java',legacy=True)
    first=tmp/'bridge.jar'
    patch('PatchPorsche',STOCK,tmp/'bridge',first)
    prev=tmp/'settings.jar'
    patch('PatchSettings',STOCK,first,tmp/'settings',prev)
    for tool in ['PatchBluetooth','PatchSmi','PatchBootAudio','PatchVehicle','PatchTel','PatchSrc','PatchNp','PatchActivating','Kombi']:
        out=tmp/(tool+'.jar')
        patch(tool, *(['patch'] if tool=='PatchVehicle' else []),STOCK,prev,classes,out)
        prev=out
    tbt=tmp/'tbt.jar'
    patch('PatchClusterTbt','patch','jp1102',STOCK,prev,classes,tbt)
    final=tmp/'page.jar'
    nav=tmp/'nav.jar'
    patch('PatchNavi',STOCK,tbt,classes,nav)
    patch('PatchPage',STOCK,nav,tmp/'page',final)
    # A deterministic build makes it possible to distinguish any software change.
    with zipfile.ZipFile(final) as z, zipfile.ZipFile(tmp/'candidate.jar','x') as result:
        for name in sorted(z.namelist()):
            if name in result.NameToInfo or not name.endswith('.class'):
                raise ValueError('Invalid archive member '+name)
            b=z.read(name)
            if int.from_bytes(b[6:8],'big')>48: raise ValueError('Too new '+name)
            if not name.startswith('local/pcm4/') and name!='de/audi/tghu/storage/Pcm4acFlush.class' and name[:-6] not in PINS:
                raise ValueError('Unreviewed shadow '+name)
            result.writestr(zipfile.ZipInfo(name),b)
        print(len(result.namelist()),'Java classes')
    return tmp/'candidate.jar'

def main():
    check_inputs()
    with tempfile.TemporaryDirectory(dir=STOCK.parent) as tmp:
        jar=build(Path(tmp))
        jar.replace(STOCK.parent/'hmi-lab.jar')
if __name__=='__main__': main()
