"""Real complete install/restore scripts on an isolated filesystem; no vehicle I/O."""
import hashlib,os,shutil,subprocess,tempfile,threading,time
from pathlib import Path
ROOT=Path(__file__).resolve().parents[2]
SOURCE=Path(os.environ.get('PCM4_COMPLETE_TEST_SOURCE',str(ROOT/'private/releases/pcm4-gem-r17-larger-text-sd/pcm4-tests')))
def sha(p):return hashlib.sha256(p.read_bytes()).hexdigest()
with tempfile.TemporaryDirectory(prefix='pcm4-complete-') as temp:
    work=Path(temp);bundle=work/'pcm4-tests';shutil.copytree(SOURCE,bundle)
    unit=work/'unit';(unit/'tmp').mkdir(parents=True)
    verifier=bundle/'integration/pcm4-verify'
    subprocess.run(['clang','-std=c99','-Wall','-Wextra','-Werror','-Inative','native/pcm4_identity.c','native/pcm4_verify.c','-o',str(verifier)],cwd=ROOT,check=True)
    variants=(bundle/'stage6/known-variants.manifest').read_text()
    legacy=work/'legacy'
    shutil.copytree(ROOT/'private/releases/pcm4-mu1476-integration-r8-menu20-cluster-options',legacy)
    shutil.copy2(ROOT/'integration/install.sh',legacy/'install.sh')
    for folder in [legacy,bundle/'stage6/full',bundle/'stage7/full']:
        shutil.copy2(verifier,folder/'pcm4-verify') if folder!=verifier.parent else None
        rows=[]
        for line in (folder/'manifest').read_text().splitlines():
            row=line.split('|')
            if row[0]=='pcm4-verify':row[3]=sha(folder/'pcm4-verify')
            rows.append('|'.join(row));variants+=row[1]+'|'+row[3]+'\n'
        (folder/'manifest').write_text('\n'.join(rows)+'\n')
    (bundle/'stage6/known-variants.manifest').write_text(variants)
    original=ROOT/'private/analysis/mu1476-aio-app50/files/eso'
    for src,dest in [('bin/apps/dio_manager','mnt/app/eso/bin/apps/dio_manager'),('hmi/lsd/lsd.sh','mnt/app/eso/hmi/lsd/lsd.sh')]:
        p=unit/dest;p.parent.mkdir(parents=True,exist_ok=True);shutil.copy2(original/src,p)
    db=unit/'private-db-fixture';db.write_bytes(b'keep OEM and project database keys unchanged')
    env=dict(os.environ,PCM4_STAGE6_TEST='1',PCM4_STAGE6_ROOT=str(unit),PCM4_INSTALL_TEST='1',PCM4_INSTALL_ROOT=str(unit))
    script=bundle/'stage6/action.sh'
    def run(action,okay=True):
        p=subprocess.run(['sh',str(script),action],env=env,capture_output=True,text=True,timeout=25)
        assert (p.returncode==0)==okay,p.stdout+p.stderr
        assert db.read_bytes()==b'keep OEM and project database keys unchanged'
        return p
    app=unit/'mnt/app/root/pcm4-projection';jar=unit/'mnt/app/eso/hmi/lsd/jars/pcm4-cluster-addon.jar'
    def stock():
        assert not app.exists() and not jar.exists()
        assert sha(unit/'mnt/app/eso/bin/apps/dio_manager')==sha(original/'bin/apps/dio_manager')
        assert sha(unit/'mnt/app/eso/hmi/lsd/lsd.sh')==sha(original/'hmi/lsd/lsd.sh')
    run('stage6-install-all')
    assert jar.read_bytes()==(bundle/'stage6/full/pcm4-cluster-addon.jar').read_bytes()
    assert (app/'enabled').exists() and (app/'autostart').exists() and (app/'initialize-settings').exists()
    assert (app/'complete-install').read_text()=='stage6\n'
    assert not (app/'stage7-page-enabled').exists()
    assert not (app/'cluster-knob').exists(), 'new advertisement experiment must remain opt-in'
    assert (unit/'tmp/pcm4-cluster-disable').exists(), 'old loaded hooks must remain disabled until reboot'
    run('stage6-status')
    run('stage6-input-knob');assert (app/'cluster-knob').read_text()=='on\n'
    run('stage6-input-status')
    run('stage6-input-passive');assert (app/'cluster-knob').read_text()=='off\n'
    run('stage6-safe-square')
    assert (app/'safe-area.conf').read_text()=='PCM4SAFE1\n74 74 300 300\nEND1\n'
    run('stage6-safe-default')
    assert (app/'safe-area.conf').read_text()=='PCM4SAFE1\n104 44 240 360\nEND1\n'
    run('stage6-safe-tall');run('stage6-safe-custom');run('stage6-safe-status')
    assert (app/'safe-area.conf').read_text()==(bundle/'stage6/safe-area/custom.conf').read_text()
    # Model the already-tested Java DB worker to verify the shipped config IPC.
    (unit/'tmp/pcm4-db-health').write_text('ready\n')
    stop=threading.Event();actions=[]
    def peer():
        last=''
        while not stop.wait(.005):
            try:
                lines=(unit/'tmp/pcm4-db-request').read_text().splitlines()
                if len(lines)!=5 or lines[4]!='END1' or lines[1]==last:continue
                last=lines[1];actions.append((lines[2],lines[3]))
                (unit/'tmp/pcm4-db-response').write_text('PCM4DBRESP1\n'+last+'\n123\nOK fixture setting\nEND1\n')
            except (OSError,IndexError):pass
    thread=threading.Thread(target=peer);thread.start()
    try:
        run('stage6-cluster-speed-on');run('stage6-cluster-turn-left');run('stage6-cluster-turn-auto')
        assert actions==[('setting','cluster-speed-on'),('setting','cluster-turn-left'),('setting','cluster-turn-auto')]
    finally:stop.set();thread.join()
    run('stage7-revert-stock');stock()
    run('stage6-revert-stock');stock()
    run('stage7-install-all')
    assert jar.read_bytes()==(bundle/'stage7/full/pcm4-cluster-addon.jar').read_bytes()
    assert (app/'stage7-page-enabled').read_text()=='add\n'
    run('stage7-status')
    (app/'safe-area.conf').write_text('PCM4SAFE1\n74 74 300 300\nEND1\n')
    run('stage6-input-knob')
    run('stage6-install-all')
    assert (app/'cluster-knob').read_text()=='on\n', 'input experiment preference must survive upgrades'
    assert (app/'safe-area.conf').read_text()=='PCM4SAFE1\n74 74 300 300\nEND1\n'
    assert not (app/'stage7-page-enabled').exists()
    assert jar.read_bytes()==(bundle/'stage6/full/pcm4-cluster-addon.jar').read_bytes()
    runtime=app/'pcm4-projection-runtime';known=runtime.read_bytes();runtime.write_bytes(b'unknown later edit')
    startup=(unit/'mnt/app/eso/bin/apps/dio_manager').read_bytes()
    run('stage6-revert-stock',False)
    assert runtime.read_bytes()==b'unknown later edit' and (unit/'mnt/app/eso/bin/apps/dio_manager').read_bytes()==startup
    runtime.write_bytes(known)
    backup=Path((app/'backup-path').read_text().strip());old=backup/'lsd.sh.original';original_bytes=old.read_bytes();old.write_bytes(b'corrupt original')
    run('stage7-revert-stock',False);assert jar.exists()
    old.write_bytes(original_bytes)
    run('stage6-revert-stock');stock()
    # A Stage5 backup must recover a later Stage6/7 JAR and native hook too.
    backup=unit/'mnt/app/root/pcm4-backup-legacy'
    p=subprocess.run(['sh',str(legacy/'install.sh'),'--install',str(backup)],env=env,capture_output=True,text=True)
    assert p.returncode==0,p.stdout+p.stderr
    old_release=ROOT/'private/releases/pcm4-gem-r11-hybrid-db-test-sd/pcm4-tests'
    shutil.copy2(old_release/'stage7/pcm4-cluster-addon-stage7.jar',jar)
    shutil.copy2(old_release/'stage6/libpcm4-carplay-stage6.so',app/'libpcm4-carplay.so')
    (app/'stage7-page-enabled').write_text('add\n');(app/'safe-area.conf').write_text('owner preference\n')
    # Old native supervisor can survive outside an earlier backup manifest.
    native=ROOT/'private/releases/pcm4-gem-r8-menu20-stream-progress-sd/pcm4-tests/integration/pcm4-supervisor'
    shutil.copy2(native,app/'pcm4-supervisor')
    run('stage7-revert-stock');stock()
    assert any(p.name.startswith('remaining-project-') for p in backup.iterdir())
    # Stock wrappers plus stale preferences can be cleaned without guessing a backup.
    app.mkdir();(app/'safe-area.conf').write_text('residue')
    run('stage6-revert-stock');stock()
    # Corrupt new payload refuses before changing an installed project.
    run('stage6-install-all');before=jar.read_bytes()
    newjar=bundle/'stage7/full/pcm4-cluster-addon.jar';newjar.write_bytes(b'corrupt payload')
    run('stage7-install-all',False);assert jar.read_bytes()==before
    run('stage6-revert-stock');stock()
    print('PASS: stock→6/7, 7→6, auto flags, status, cross-stage/idempotent stock restore, historical overlays, corrupt backup/payload refusal, unknown-edit preservation, residue cleanup, DB untouched')
