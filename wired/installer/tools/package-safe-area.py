#!/usr/bin/env python3
"""Build a new additive release without replacing the previous release artifacts."""
import hashlib
import json
from pathlib import Path
import shutil
import zipfile
import argparse

ROOT=Path(__file__).resolve().parents[3]
BASE=ROOT/'private/releases/pcm4-gem-r9-stage6-stage7-sd'
BUILD=ROOT/'private/releases/safe-area-build'
OUT=ROOT/'private/releases/pcm4-gem-r10-safe-area-sd'
def sha(p):return hashlib.sha256(p.read_bytes()).hexdigest()
def main():
    parser=argparse.ArgumentParser();parser.add_argument('--revision',default='r10-safe-area',choices=['r10-safe-area','r11-hybrid-db-test'])
    revision=parser.parse_args().revision
    global OUT
    OUT=ROOT/'private/releases'/('pcm4-gem-'+revision+'-sd')
    assert not OUT.exists(),'Release already exists; inspect before replacing'
    shutil.copytree(BASE,OUT)
    project=OUT/'pcm4-tests';stage=project/'stage6'
    shutil.copy2(ROOT/'wired/installer/action.sh',stage/'action.sh')
    shutil.copytree(ROOT/'wired/installer/safe-area',stage/'safe-area')
    shutil.copy2(ROOT/'wired/installer/SAFE_AREA.md',stage/'SAFE_AREA.md')
    shutil.copy2(ROOT/'wired/installer/README.md',stage/'README.md')
    shutil.copy2(ROOT/'wired/installer/HYBRID_TEST.md',stage/'HYBRID_TEST.md')
    shutil.copy2(ROOT/'private/releases/stage6-db-build/native/libpcm4-carplay-stage6.so',stage/'libpcm4-carplay-stage6.so')
    (stage/'payload.manifest').write_text(''.join(n+'|'+sha(stage/n)+'\n' for n in ['pcm4-cluster-addon-stage6.jar','libpcm4-carplay-stage6.so']))
    items=[('stage6-safe-status','Safe area - STATUS'),('stage6-safe-default','Safe area - DEFAULT 300x300'),
           ('stage6-safe-tall','Safe area - TALL 240x360'),('stage6-safe-custom','Safe area - APPLY CUSTOM FROM SD')]
    fragment='# BEGIN PCM4 SAFE AREA v1\nscreen PCM4_SafeArea PCM4_tests\n\n'
    for action,label in items:
        fragment+='script\n    value sys 1 0x0100 "/net/mmx/fs/sda0/esd/scripts/pcm4-'+action+'.sh"\n    label "'+label+'"\n\n'
        p=OUT/'esd/scripts'/('pcm4-'+action+'.sh')
        p.write_text('#!/bin/sh\n/bin/sh /net/mmx/fs/sda0/pcm4-tests/stage6/entry.sh '+action+'\n');p.chmod(0o755)
    fragment+='# END PCM4 SAFE AREA v1\n'
    launcher=OUT/'esd/Launcher-sda0.esd';old=launcher.read_bytes()
    newline=b'\r\n' if b'\r\n' in old else b'\n'
    launcher.write_bytes(old+newline+fragment.encode().replace(b'\n',newline))
    (project/'safe-area-menu.esd').write_text(fragment)
    record=json.loads((stage/'BUILD_RECORD.json').read_text())
    record.update(revision=revision,stage6_hook_sha256=sha(stage/'libpcm4-carplay-stage6.so'),
                  added_safe_area_actions=4,vehicle_tested=False)
    (stage/'BUILD_RECORD.json').write_text(json.dumps(record,indent=2)+'\n')
    (OUT/'README-SAFE-AREA.md').write_text('Read pcm4-tests/stage6/SAFE_AREA.md. New Stage6/7 hook required; Stage5 remains unchanged.\nSHA256SUMS-safe-area supersedes earlier manifests for modified overlay files and the extended launcher.\n')
    (OUT/'README-HYBRID-TEST.md').write_text('Read pcm4-tests/stage6/HYBRID_TEST.md. Stage6 JAVA DB TEST now preserves active Stage5 rendering; ENABLE AUTO accepts that exact hybrid. Restart to load Java. Compiled binaries unchanged from r10.\n')
    allowed={'esd/Launcher-sda0.esd','pcm4-tests/stage6/action.sh','pcm4-tests/stage6/payload.manifest',
             'pcm4-tests/stage6/libpcm4-carplay-stage6.so','pcm4-tests/stage6/BUILD_RECORD.json','pcm4-tests/stage6/README.md'}
    unchanged=0
    for p in BASE.rglob('*'):
        if not p.is_file():continue
        rel=p.relative_to(BASE).as_posix()
        if rel not in allowed:assert p.read_bytes()==(OUT/rel).read_bytes(),rel;unchanged+=1
    assert launcher.read_bytes().startswith(old)
    manifest=OUT/'SHA256SUMS-safe-area'
    manifest.write_text(''.join(sha(p)+'  '+p.relative_to(OUT).as_posix()+'\n' for p in sorted(OUT.rglob('*')) if p.is_file() and p!=manifest))
    archives=[]
    targets=[(OUT,ROOT/'private/releases'/(OUT.name+'.zip'))]
    source=BUILD/('pcm4-'+revision+'-source');source.mkdir()
    for name,src in [('native','native'),('stage6','wired/installer'),('stage7','wired/settings-page')]:
        shutil.copytree(ROOT/src,source/name,ignore=shutil.ignore_patterns('__pycache__','*.jar','*.class'))
    (source/'tests').mkdir();shutil.copy2(ROOT/'tests/test_pcm4_hook.c',source/'tests/test_pcm4_hook.c')
    targets.append((source,ROOT/'private/releases'/('pcm4-'+revision+'-source.zip')))
    for folder,path in targets:
        with zipfile.ZipFile(path,'w',zipfile.ZIP_DEFLATED) as z:
            for p in sorted(folder.rglob('*')):
                if p.is_file():z.write(p,folder.name+'/'+p.relative_to(folder).as_posix())
        with zipfile.ZipFile(path) as z:assert z.testzip() is None
        archives.append(path)
    (ROOT/'private/releases'/('SHA256SUMS-'+revision+'.txt')).write_text(''.join(sha(p)+'  '+p.name+'\n' for p in archives))
    report={'revision':revision,'stage5_preserved':True,'previous_files_preserved':unchanged,
            'launcher_previous_prefix_preserved':True,'new_actions':4,'hook_sha256':sha(stage/'libpcm4-carplay-stage6.so'),
            'vehicle_tested':False,'sd_card_updated':False,'archives':{p.name:sha(p) for p in archives}}
    (BUILD/('package-'+revision+'.json')).write_text(json.dumps(report,indent=2)+'\n');print(json.dumps(report,indent=2))
if __name__=='__main__':main()
