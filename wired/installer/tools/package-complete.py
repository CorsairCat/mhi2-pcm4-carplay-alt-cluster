#!/usr/bin/env python3
"""Private clean Stage6/7 SD release. Never changes mounted media or vehicle."""
import hashlib,json,re,shutil,subprocess,zipfile
from pathlib import Path
ROOT=Path(__file__).resolve().parents[3]
REV='r17-larger-text'
BASE=ROOT/'private/releases/pcm4-gem-r11-hybrid-db-test-sd'
OUT=ROOT/'private/releases'/('pcm4-gem-'+REV+'-sd')
CAND=ROOT/'private/releases/complete-build'
HOOK=ROOT/'private/releases/stage6-db-build/native/libpcm4-carplay-stage6.so'
GROUPS=[('Install_without_PCM_native_UI','main',[
('stage6-install-all','Install without PCM native UI'),
('stage6-revert-stock','Revert everything to stock'),
('stage6-stop-all','STOP / DISABLE override'),
('stage6-db-status','DB status'),('stage6-status','Installed status'),
('stage6-collect','Collect diagnostic logs')]),
('PCM4_Override_Options','Install_without_PCM_native_UI',[
('stage6-override-on','Override - ON'),('stage6-override-off','Override - OFF'),
('stage6-cluster-card','Map + instructions'),('stage6-cluster-map','Map only'),
('stage6-cluster-instruction','Instructions only'),('stage6-cluster-speed-on','Speed limit - ON'),
('stage6-cluster-speed-off','Speed limit - OFF'),('stage6-cluster-eta-on','ETA - ON'),
('stage6-cluster-eta-off','ETA - OFF'),('stage6-safe-default','Safe area - default 240 x 360'),
('stage6-safe-square','Safe area - square 300 x 300'),('stage6-safe-status','Safe area - status'),
('stage6-safe-custom','Safe area - APPLY custom.conf'),
('stage6-cluster-turn-auto','Turn card - automatic'),('stage6-cluster-turn-left','Turn card - left'),
('stage6-cluster-turn-top','Turn card - top'),('stage6-cluster-turn-right','Turn card - right'),
('stage6-input-knob','Input - knob (FPS test)'),('stage6-input-passive','Input - passive (baseline)'),
('stage6-input-status','Input advertisement - status')]),
('Install_with_PCM_native_UI','main',[
('stage7-install-all','Install with PCM native UI'),
('stage7-revert-stock','Revert everything to stock'),
('stage7-status','Installed status'),('stage7-page-result','CAR page result'),
('stage7-wireless-baseline','Wireless CarPlay baseline'),
('stage6-collect','Collect diagnostic logs')])]
def sha(p):return hashlib.sha256(p.read_bytes()).hexdigest()
def main():
    if OUT.exists():raise SystemExit('Refuse existing output')
    shutil.copytree(BASE,OUT)
    project=OUT/'pcm4-tests'
    # Runtime logs and receipts belong to their returned-run backup, not a release.
    for name in ['logs','state','backups']:
        if (project/name).exists():shutil.rmtree(project/name)
        (project/name).mkdir()
    # Remove old project menu definitions; preserve every non-project M.I.B. menu.
    launcher=OUT/'esd/Launcher-sda0.esd'
    raw=launcher.read_bytes();newline=b'\r\n' if b'\r\n' in raw else b'\n'
    text=raw.decode().replace('\r\n','\n')
    text=re.sub(r'# BEGIN PCM4 ([^\n]+)\n.*?# END PCM4 \1\n?','',text,flags=re.S)
    assert not re.search(r'^screen\s+PCM4_',text,re.M),'Unrecognized old project menu block'
    fragment='# BEGIN PCM4 COMPLETE MENU v1\n'
    for screen,parent,items in GROUPS:
        fragment+='screen '+screen+' '+parent+'\n\n'
        for action,label in items:
            fragment+='script\n    value sys 1 0x0100 "/net/mmx/fs/sda0/esd/scripts/pcm4-'+action+'.sh"\n    label "'+label+'"\n\n'
    fragment+='# END PCM4 COMPLETE MENU v1\n'
    launcher.write_bytes((text+'\n'+fragment).replace('\n',newline.decode()).encode())
    # Hide obsolete actions by removing their old entry wrappers from this NEW
    # release only. Preserved older packages/backups remain available locally.
    for p in (OUT/'esd/scripts').glob('pcm4-*.sh'):p.unlink()
    for _,_,items in GROUPS:
        for action,_ in items:
            p=OUT/'esd/scripts'/('pcm4-'+action+'.sh')
            p.write_text('#!/bin/sh\n/bin/sh /net/mmx/fs/sda0/pcm4-tests/stage6/entry.sh '+action+'\n');p.chmod(0o755)
    for name in ['action.sh','entry.sh','dispatch.sh','complete.sh','collect.sh']:
        shutil.copy2(ROOT/'wired/installer'/name,project/'stage6'/name)
    shutil.copy2(ROOT/'wired/installer/current-action.sh',project/'stage6/action.sh')
    shutil.copy2(ROOT/'wired/installer/safe-area/action.sh',project/'stage6/safe-area/action.sh')
    shutil.copy2(ROOT/'integration/install.sh',project/'integration/install.sh')
    for stage in ['stage6','stage7']:
        shutil.copy2(CAND/('pcm4-cluster-addon-'+stage+'.jar'),project/stage/('pcm4-cluster-addon-'+stage+'.jar'))
        full=project/stage/'full'
        if full.exists():shutil.rmtree(full)
        shutil.copytree(BASE/'pcm4-tests/integration',full)
        shutil.copy2(ROOT/'integration/install.sh',full/'install.sh')
        shutil.copy2(CAND/('pcm4-cluster-addon-'+stage+'.jar'),full/'pcm4-cluster-addon.jar')
        shutil.copy2(CAND/'pcm4-projection-runtime',full/'pcm4-projection-runtime')
        shutil.copy2(HOOK,full/'libpcm4-carplay.so')
        rows=[]
        for line in (full/'manifest').read_text().splitlines():
            row=line.split('|');row[3]=sha(full/row[0]);rows.append('|'.join(row))
        (full/'manifest').write_text('\n'.join(rows)+'\n')
        (full/'SHA256SUMS').write_text(''.join(sha(p)+'  '+p.name+'\n' for p in sorted(full.iterdir()) if p.is_file() and p.name!='SHA256SUMS'))
    shutil.copy2(ROOT/'wired/settings-page/wireless-baseline.sh',project/'stage7/wireless-baseline.sh')
    common=project/'integration'
    (common/'SHA256SUMS').write_text(''.join(sha(p)+'  '+p.name+'\n' for p in sorted(common.iterdir()) if p.is_file() and p.name!='SHA256SUMS'))
    # Compatibility overlay actions and their status checks also get new payload hashes.
    for stage,names in [('stage6',['pcm4-cluster-addon-stage6.jar','libpcm4-carplay-stage6.so']),('stage7',['pcm4-cluster-addon-stage7.jar'])]:
        (project/stage/'payload.manifest').write_text(''.join(n+'|'+sha(project/stage/n)+'\n' for n in names))
    # Exact known released/project build identities; target paths are constrained
    # by the original restore manifest, never inferred from arbitrary filenames.
    known=set()
    allowed={'dio_manager','lsd.sh','libpcm4-carplay.so','pcm4-projection-runtime','pcm4-verify','control.sh','supervisor.sh','pcm4-supervisor','pcm4-cluster-addon.jar'}
    for manifest in (ROOT/'private/releases').rglob('manifest'):
        if not manifest.is_file():continue
        for line in manifest.read_text(errors='replace').splitlines():
            row=line.split('|')
            if len(row)==5 and row[0] in allowed and re.fullmatch('[0-9a-f]{64}',row[3]):
                known.add((row[1],row[3]))
                if re.fullmatch('[0-9a-f]{64}',row[4]):known.add((row[1],row[4]))
    for manifest in (ROOT/'private/releases').rglob('payload.manifest'):
        for line in manifest.read_text().splitlines():
            row=line.split('|')
            if len(row)!=2:continue
            if row[0] in ['pcm4-cluster-addon-stage6.jar','pcm4-cluster-addon-stage7.jar']:target='/mnt/app/eso/hmi/lsd/jars/pcm4-cluster-addon.jar'
            elif row[0]=='libpcm4-carplay-stage6.so':target='/mnt/app/root/pcm4-projection/libpcm4-carplay.so'
            else:continue
            if re.fullmatch('[0-9a-f]{64}',row[1]):known.add((target,row[1]))
    # Latest candidate page fix and runtime may not yet exist in older release manifests.
    for stage in ['stage6','stage7']:
        for line in (project/stage/'full/manifest').read_text().splitlines():
            row=line.split('|');known.add((row[1],row[3]))
    previous=ROOT/'private/releases/safe-area-build/previous-stage6-hook.so'
    if previous.exists():known.add(('/mnt/app/root/pcm4-projection/libpcm4-carplay.so',sha(previous)))
    registry=project/'stage6/known-variants.manifest'
    registry.write_text(''.join(p+'|'+h+'\n' for p,h in sorted(known)))
    # Older instructions describe workflows no longer exposed by this release.
    archive_docs=OUT/'docs/legacy';archive_docs.mkdir(parents=True,exist_ok=True)
    for name in ['MENU_DIAGNOSTIC_README.md','R7_TEST_README.md','README-HYBRID-TEST.md','README-SAFE-AREA.md','README-STAGE6-STAGE7.md']:
        if (OUT/name).exists():shutil.move(str(OUT/name),archive_docs/name)
    project_docs=archive_docs/'project';project_docs.mkdir()
    for p in project.glob('*.md'):shutil.move(str(p),project_docs/p.name)
    (project/'README.md').write_text('Use ../README-INSTALL.md for the complete Stage6/Stage7 workflow. Older guides are archived under ../docs/legacy/.\n')
    shutil.copy2(ROOT/'wired/installer/COMPLETE_INSTALL.md',OUT/'README-INSTALL.md')
    shutil.copy2(ROOT/'wired/installer/COMPLETE_INSTALL.md',project/'stage6/COMPLETE_INSTALL.md')
    record={'revision':REV,'vehicle_tested':False,'menus':[x[0] for x in GROUPS],
            'native_hook_sha256':sha(HOOK),'cluster_input_default':'passive; optional independent OEM-generated knob advertisement + features=2',
            'video_forwarding':'combined header/body sendmsg; TCP_NODELAY; writable wait only on EAGAIN',
            'known_variant_rows':len(known),'heartbeat':'single file PID + embedded realtime, 500ms',
            'stage6_full_manifest_sha256':sha(project/'stage6/full/manifest'),
            'stage7_full_manifest_sha256':sha(project/'stage7/full/manifest'),
            'stock_recovery_requires_verified_originals':True,'database_keys_removed':False}
    (project/'stage6/BUILD_RECORD.json').write_text(json.dumps(record,indent=2)+'\n')
    for p in list(project.glob('stage6/*.sh'))+[project/'integration/install.sh']:
        subprocess.run(['sh','-n',str(p)],check=True)
    # Physically exclude historical stages, patterns, mocks and their payloads.
    # Diagnostic capture stays available, separate from the old controlled tests.
    diag=project/'diagnostics';diag.mkdir();(diag/'bin').mkdir()
    for name in ['collect.sh','health.sh','performance.sh','ports.sh']:
        shutil.copy2(project/'controlled'/name,diag/name)
    for name in ['diag-stdio.so','pcm4tools.exe']:
        shutil.copy2(project/'controlled/bin'/name,diag/'bin'/name)
    keep={'stage6','stage7','integration','diagnostics','logs','state','backups',
          'README.md','LICENSE','sd-rw.sh','sdprobe.exe','pcm4tools.exe'}
    for p in list(project.iterdir()):
        if p.name not in keep:
            shutil.rmtree(p) if p.is_dir() else p.unlink()
    for p in list((project/'integration').iterdir()):
        if p.name not in {'install.sh','pcm4-verify'}:
            shutil.rmtree(p) if p.is_dir() else p.unlink()
    for stage,keep in [('stage6',{'action.sh','entry.sh','dispatch.sh','complete.sh','collect.sh','full','safe-area','known-variants.manifest','BUILD_RECORD.json','COMPLETE_INSTALL.md'}),('stage7',{'full','wireless-baseline.sh'})]:
        for p in list((project/stage).iterdir()):
            if p.name not in keep:shutil.rmtree(p) if p.is_dir() else p.unlink()
    for stage in ['stage6','stage7']:
        full=project/stage/'full'
        required={'install.sh','manifest','SHA256SUMS'}
        required.update(line.split('|')[0] for line in (full/'manifest').read_text().splitlines())
        for p in list(full.iterdir()):
            if p.name not in required:shutil.rmtree(p) if p.is_dir() else p.unlink()
        (full/'SHA256SUMS').write_text(''.join(sha(p)+'  '+p.name+'\n' for p in sorted(full.iterdir()) if p.is_file() and p.name!='SHA256SUMS'))
    # Old instructions remain in earlier local releases, not on this SD.
    shutil.rmtree(OUT/'docs')
    (project/'README.md').write_text('Choose Install without PCM native UI or Install with PCM native UI. Read ../README-INSTALL.md. Diagnostics and stock recovery are shared.\n')
    (OUT/'mod/custom.sh').write_text('#!/bin/sh\n/bin/sh /net/mmx/fs/sda0/pcm4-tests/sd-rw.sh\n')
    (OUT/'mod/custom.sh').chmod(0o755)
    # Superseded checksum files describe the old menu tree; keep them only in
    # older releases. This clean release has one authoritative checksum file.
    for p in OUT.glob('SHA256SUMS*'):p.unlink()
    sums=OUT/'SHA256SUMS'
    sums.write_text(''.join(sha(p)+'  '+p.relative_to(OUT).as_posix()+'\n' for p in sorted(OUT.rglob('*')) if p.is_file() and p!=sums))
    archive=ROOT/'private/releases'/(OUT.name+'.zip')
    if archive.exists():raise SystemExit('Refuse existing archive')
    with zipfile.ZipFile(archive,'w',zipfile.ZIP_DEFLATED) as z:
        for p in sorted(OUT.rglob('*')):
            if p.is_file():z.write(p,OUT.name+'/'+p.relative_to(OUT).as_posix())
    with zipfile.ZipFile(archive) as z:assert z.testzip() is None
    (ROOT/'private/releases'/('SHA256SUMS-'+REV+'.txt')).write_text(sha(archive)+'  '+archive.name+'\n')
    print(json.dumps(record,indent=2));print(OUT)
if __name__=='__main__':main()
