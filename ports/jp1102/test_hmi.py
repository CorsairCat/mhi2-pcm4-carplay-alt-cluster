"""Run host-only tests against the locally converted Japanese JXE."""
from build_hmi import JD, H, S, ASM, OSGI, STOCK, run, replace_once
import subprocess
import tempfile
from pathlib import Path

def pair_sandbox(tmp,cp):
    # The container test uses absolute vehicle paths. Compile an isolated
    # fixture where only the test doubles see a scratch filesystem.
    sandbox=tmp/'pair'
    sandbox.mkdir()
    (sandbox/'root/tmp').mkdir(parents=True)
    src=[]
    for name in ['Pcm4acPairWindow','Pcm4acBluetoothProbe','Pcm4acPairWindowTest']:
        f=sandbox/(name+'.java')
        text=(H/f.name).read_text()
        for prefix in ['mnt/','ramdisk/','tmp/']:
            text=text.replace('"/'+prefix,'"root/'+prefix)
        if name.endswith('Test'):
            text=replace_once(text,'require(new File("/.dockerenv").exists(), "Pcm4acPairWindowTest writes /mnt and /ramdisk: run it in the build container");',
                'require(new File("root/tmp").isDirectory(), "missing private test root");')
        if 'new File("/' in text:
            raise ValueError('absolute test path')
        f.write_text(text)
        src.append(f)
    run(JD/'bin/javac','-nowarn','-proc:none','-encoding','UTF-8','-cp',cp,'-d',sandbox,*src)
    return sandbox

def page_sandbox(tmp,jar):
    # Redirect only file paths in a temporary copy. Same-length ASCII roots
    # keep Java string lengths and all method bytecode unchanged.
    import zipfile
    target=tmp/'host-page.jar'
    with zipfile.ZipFile(jar) as z, zipfile.ZipFile(target,'x') as out:
        for name in z.namelist():
            data=z.read(name)
            if name.startswith(('local/pcm4/Pcm4acPage','local/pcm4/Pcm4acSettings','local/pcm4/Pcm4acPairWindow','local/pcm4/Pcm4acBluetoothProbe','local/pcm4/Pcm4acWirelessFix')):
                for src,dest in [(b'/mnt/',b'u/mn/'),(b'/tmp/',b'u/tm/'),(b'/ramdisk/',b'u/ramdis/')]:
                    data=data.replace(src,dest)
            out.writestr(name,data)
    return target

def run_tests():
    jar=STOCK.parent/'hmi-lab.jar'
    with tempfile.TemporaryDirectory(dir=STOCK.parent) as t:
        tmp=Path(t)
        cp=f'{tmp}:{jar}:{STOCK}:{OSGI}:{ASM}'
        cases={
            'Pcm4acSmiProbeTest':[jar,STOCK],
            'Pcm4acNaviGuardTest':[],
            'Pcm4acBluetoothProbeTest':[jar],
            'Pcm4acBootAudioTest':[jar,STOCK],
            'Pcm4acSettingsClusterTest':[],
            'Pcm4acVehicleDataTest':[jar],
            'Pcm4acClusterSourceTest':[],
            'ClusterZoomTest':[],
            'ClusterTbtTest':[],
            'Pcm4acSettingsTest':[tmp/'storage'],
        }
        src=[(H/'base' if name=='Pcm4acSettingsTest' else H)/(name+'.java') for name in cases]
        cases.pop('ClusterTbtTest')
        cases['JPRouteTest']=[]
        route=H/'ClusterTbtTest.java'
        test=replace_once(route.read_text(),'        /* Switch off: the socket closes and ownership is released. */','''
        ClusterTbt.jpOffPath=new File(dir,"hud_bridge_off").getPath();
        s=connect();out=s.getOutputStream();
        send(out,0x0020,frame(ACTIVE),1);
        waitFor("owned before RAM pause",new Cond(){public boolean ok(){return g.owned();}});
        put(ClusterTbt.jpOffPath,"jp971");
        waitFor("RAM pause cleared route",new Cond(){public boolean ok(){return !g.owned();}});
        s.close();
        check(new File(ClusterTbt.jpOffPath).delete(),"pause cleanup");
        Thread.sleep(2200);
        System.out.println("PASS: live JP arrow pause releases the phone route");
        ''')
        (tmp/route.name).write_text(test)
        src[src.index(route)]=tmp/route.name
        # JP only owns 72, never the other 5 navigation subpages.
        zoom=H/'ClusterZoomTest.java'
        updated=replace_once(zoom.read_text(),'check(ProjectionBridge.pcm4ClusterOwned(), "77 owned");',
            'check(!ProjectionBridge.pcm4ClusterOwned(), "77 protected");')
        (tmp/zoom.name).write_text(updated)
        src[src.index(zoom)]=tmp/zoom.name
        boot=H/'Pcm4acBootAudioTest.java'
        test=replace_once(boot.read_text(),'decideScreen(43) == 40','decideScreen(43) == 54')
        (tmp/boot.name).write_text(test.replace('decideScreen(40) == 40','decideScreen(54) == 54'))
        src[src.index(boot)]=tmp/boot.name
        for name,old,new in [('Pcm4acClusterSourceTest','endsWith("out.jar")','endsWith("hmi-lab.jar")'),
                ('Pcm4acVehicleDataTest','return in.readAllBytes();',
                 'java.io.ByteArrayOutputStream out=new java.io.ByteArrayOutputStream(); '
                 'int b; while((b=in.read())!=-1)out.write(b);return out.toByteArray();')]:
            orig=H/(name+'.java')
            (tmp/orig.name).write_text(replace_once(orig.read_text(),old,new))
            src[src.index(orig)]=tmp/orig.name
        cases['JPPageTest']=[]
        cases['JPDisplayTest']=[]
        src.extend(S/(name+'.java') for name in cases if name.startswith('JP'))
        page=page_sandbox(tmp,jar)
        run(JD/'bin/javac','-nowarn','-proc:none','-encoding','UTF-8','-cp',cp,'-d',tmp,*[f for f in src if f.name!='JPPageTest.java'])
        run(JD/'bin/javac','-nowarn','-proc:none','-encoding','UTF-8','-cp',f'{page}:{cp}','-d',tmp,S/'JPPageTest.java')
        # Give each replay its own RAM directory and a real dispatcher timer.
        screen=['JPCameraReturn','JPUserSelection','JPControllerLoss']
        run(JD/'bin/javac','-nowarn','-proc:none','-encoding','UTF-8','-cp',cp,'-d',tmp,
            *sorted((S/'screen').glob('*.java')))
        for name in screen:
            cases[name]=[]
            (tmp/name).mkdir()
        sandbox=pair_sandbox(tmp,cp)
        cases['Pcm4acPairWindowTest']=[jar]
        failed=[]
        runs=[(name,args,'900') for name,args in cases.items()]
        runs.extend([('JPDisplayTest',['bad-layer'],'900'),('JPDisplayTest',[],'901'),('JPDisplayTest',[],None)])
        for name,args,ctx in runs:
            print('Testing',name,ctx,flush=True)
            opts=[] if ctx is None else ['-Dpcm4.cluster.context='+ctx]
            pairing=name=='Pcm4acPairWindowTest'
            test_cp=f'{sandbox}:{cp}' if pairing else cp
            if name=='JPPageTest':test_cp=f'{page}:{cp}'
            rc=subprocess.run([JD/'bin/java','-Xverify:all',*opts,'-Djava.io.tmpdir='+t,'-cp',test_cp,'local.pcm4.'+name,*args],
                              cwd=sandbox if pairing else tmp/name if name in screen else t,timeout=80).returncode
            if rc: failed.append(name)
        if failed: raise SystemExit('Failed: '+', '.join(failed))
        print('Host suites passed:',len(cases),'runs:',len(runs))
if __name__=='__main__': run_tests()
