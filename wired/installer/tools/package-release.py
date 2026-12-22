#!/usr/bin/env python3
"""Build a Stage6/7 overlay while preserving the complete Stage5 SD baseline."""
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import zipfile

ROOT=Path(__file__).resolve().parents[3]
SRC={'stage6':ROOT/'wired/installer','stage7':ROOT/'wired/settings-page'}
BUILD=ROOT/'private/releases/stage6-db-build'
BASE=ROOT/'private/releases/pcm4-gem-r8-menu20-cluster-options-sd'
REV='r9-stage6-stage7'
SD=ROOT/'private/releases'/('pcm4-gem-'+REV+'-sd')
BEGIN=b'# BEGIN PCM4 STAGE6 STAGE7 MENU v1'
END=b'# END PCM4 STAGE6 STAGE7 MENU v1'
GROUPS=[('PCM4_Stage6_DB','PCM4_tests',[
 ('stage6-install-test','Stage6 - INSTALL JAVA DB TEST'),
 ('stage6-probe','Stage6 - J9 LINKAGE PROBE'),
 ('stage6-db-status','Stage6 - DB STATUS'),
 ('stage6-probe-write','Stage6 - DB TEST WRITE'),
 ('stage6-probe-read','Stage6 - DB READ AFTER RESTART'),
 ('stage6-install-full','Stage6 - INSTALL FULL DB OVERRIDE'),
 ('stage6-migrate','Stage6 - MIGRATE CURRENT SETTINGS'),
 ('stage6-enable-auto','Stage6 - ENABLE AUTO, then restart'),
 ('stage6-status','Stage6 - STATUS / RAM snapshots'),
 ('stage6-restore','Stage6 - RESTORE STAGE5 BINARIES')]),
 ('PCM4_Stage6_Options','PCM4_Stage6_DB',[
 ('stage6-override-on','Cluster CarPlay override - ON'),
 ('stage6-override-off','Cluster CarPlay override - OFF'),
 ('stage6-cluster-card','Cluster mode - MAP + INSTRUCTIONS'),
 ('stage6-cluster-map','Cluster mode - MAP ONLY'),
 ('stage6-cluster-instruction','Cluster mode - INSTRUCTIONS ONLY'),
 ('stage6-cluster-speed-on','Show speed limit - ON'),
 ('stage6-cluster-speed-off','Show speed limit - OFF'),
 ('stage6-cluster-eta-on','Show ETA - ON'),
 ('stage6-cluster-eta-off','Show ETA - OFF')]),
 ('PCM4_Stage7_CAR_Page','PCM4_tests',[
 ('stage7-install-test','Stage7 - INSTALL PAGE CONSTRUCTION TEST'),
 ('stage7-probe','Stage7 - J9 PAGE LINKAGE PROBE'),
 ('stage7-page-result','Stage7 - READ PAGE TEST RESULT'),
 ('stage7-install-add','Stage7 - ADD CARPLAY SETTINGS PAGE'),
 ('stage7-status','Stage7 - STATUS'),
 ('stage7-restore-stage6','Stage7 - RESTORE STAGE6 FULL BINARIES')])]

def sha(p):return hashlib.sha256(p.read_bytes()).hexdigest()
def menu():
 text=BEGIN.decode()+'\n'
 for screen,parent,items in GROUPS:
  text+='screen '+screen+' '+parent+'\n\n'
  for action,label in items:
   text+='script\n    value sys 1 0x0100 "/net/mmx/fs/sda0/esd/scripts/pcm4-'+action+'.sh"\n    label "'+label+'"\n\n'
 return (text+END.decode()+'\n').encode()
def zip_tree(folder,path):
 with zipfile.ZipFile(path,'w',zipfile.ZIP_DEFLATED) as z:
  for p in sorted(folder.rglob('*')):
   if p.is_file():z.write(p,folder.name+'/'+p.relative_to(folder).as_posix())
 with zipfile.ZipFile(path) as z:
  assert z.testzip() is None
  for p in folder.rglob('*'):
   if p.is_file():assert z.read(folder.name+'/'+p.relative_to(folder).as_posix())==p.read_bytes()

def main():
 assert not SD.exists(),'Refuse to replace an existing release directory'
 shutil.copytree(BASE,SD);project=SD/'pcm4-tests'
 for stage in ['stage6','stage7']:
  dest=project/stage;dest.mkdir()
  shutil.copy2(SRC[stage]/'README.md',dest/'README.md')
 for name in ['action.sh','entry.sh','dispatch.sh']:
  shutil.copy2(ROOT/'wired/installer'/name,project/'stage6'/name);(project/'stage6'/name).chmod(0o755)
 shutil.copy2(BUILD/'pcm4-cluster-addon-stage6.jar',project/'stage6/pcm4-cluster-addon-stage6.jar')
 shutil.copy2(BUILD/'native/libpcm4-carplay-stage6.so',project/'stage6/libpcm4-carplay-stage6.so')
 shutil.copy2(BUILD/'pcm4-cluster-addon-stage7.jar',project/'stage7/pcm4-cluster-addon-stage7.jar')
 for stage,names in [('stage6',['pcm4-cluster-addon-stage6.jar','libpcm4-carplay-stage6.so']),('stage7',['pcm4-cluster-addon-stage7.jar'])]:
  (project/stage/'payload.manifest').write_text(''.join(n+'|'+sha(project/stage/n)+'\n' for n in names))
 fragment=menu();(project/'stage6-stage7-menu.esd').write_bytes(fragment)
 launcher=SD/'esd/Launcher-sda0.esd';old=launcher.read_bytes();assert BEGIN not in old
 newline=b'\r\n' if b'\r\n' in old else b'\n'
 launcher.write_bytes(old+newline+fragment.replace(b'\n',newline))
 for _,_,items in GROUPS:
  for action,_ in items:
   p=SD/'esd/scripts'/('pcm4-'+action+'.sh')
   p.write_text('#!/bin/sh\n/bin/sh /net/mmx/fs/sda0/pcm4-tests/stage6/entry.sh '+action+'\n');p.chmod(0o755)
 for p in (project/'stage6').glob('*.sh'):subprocess.run(['sh','-n',str(p)],check=True)
 # Preserve every existing file except the launcher, whose entire old content
 # remains a byte-exact prefix. In particular ALL Stage5 scripts/binaries remain.
 unchanged=0
 for p in BASE.rglob('*'):
  if not p.is_file():continue
  rel=p.relative_to(BASE);new=SD/rel
  if rel.as_posix()=='esd/Launcher-sda0.esd':assert new.read_bytes().startswith(p.read_bytes())
  else:assert new.read_bytes()==p.read_bytes(),rel;unchanged+=1
 # Inspect actual addon entries instead of trusting a build log assertion.
 j5=project/'integration/pcm4-cluster-addon.jar';j6=project/'stage6/pcm4-cluster-addon-stage6.jar';j7=project/'stage7/pcm4-cluster-addon-stage7.jar'
 with zipfile.ZipFile(j5) as a,zipfile.ZipFile(j6) as b,zipfile.ZipFile(j7) as c:
  for n in a.namelist():assert a.read(n)==b.read(n)==c.read(n),n
  for n in b.namelist():assert b.read(n)==c.read(n),n
  for jar in [b,c]:
   for n in jar.namelist():
    if n.endswith('.class'):assert int.from_bytes(jar.read(n)[6:8],'big')<=48,n
 report={'revision':REV,'vehicle_tested':False,'stage5_existing_files_unchanged':unchanged,
         'only_existing_file_extended':'esd/Launcher-sda0.esd','stage5_launcher_original_prefix_preserved':True,
         'new_menu_actions':sum(len(x[2]) for x in GROUPS),'no_new_action_locks_or_test_receipt_gates':True,
         'stage6_jar_sha256':sha(j6),'stage7_jar_sha256':sha(j7),
         'stage6_hook_sha256':sha(project/'stage6/libpcm4-carplay-stage6.so'),
         'stage5_addon_entries_preserved':True,'stage6_addon_entries_preserved_in_stage7':True}
 (project/'stage6/BUILD_RECORD.json').write_text(json.dumps(report,indent=2)+'\n')
 (SD/'README-STAGE6-STAGE7.md').write_text('Stage5 is retained unchanged. Start with pcm4-tests/stage6/README.md, then pcm4-tests/stage7/README.md. New menu actions have no prior-test locks. Run one at a time. No Stage6/7 vehicle test is claimed.\n\nThe original baseline SHA256SUMS-pcm4-sd remains as evidence of the original release; its launcher hash is superseded by SHA256SUMS-stage6-stage7 because only new menu content was appended.\n')
 manifest=SD/'SHA256SUMS-stage6-stage7'
 manifest.write_text(''.join(sha(p)+'  '+p.relative_to(SD).as_posix()+'\n' for p in sorted(SD.rglob('*')) if p.is_file() and p!=manifest))
 archives=[]
 p=ROOT/'private/releases'/(SD.name+'.zip');zip_tree(SD,p);archives.append(p)
 override=BUILD/'pcm4-stage6-stage7-binary-override'
 override.mkdir()
 for stage in ['stage6','stage7']:shutil.copytree(project/stage,override/'pcm4-tests'/stage)
 shutil.copy2(SD/'README-STAGE6-STAGE7.md',override/'README.md')
 p=ROOT/'private/releases/pcm4-stage6-stage7-binary-override.zip';zip_tree(override,p);archives.append(p)
 source=BUILD/'pcm4-stage6-stage7-source';source.mkdir()
 for folder,src in [('stage6',SRC['stage6']),('stage7',SRC['stage7']),('native',ROOT/'native'),('hmi',ROOT/'hmi')]:
  shutil.copytree(src,source/folder,ignore=shutil.ignore_patterns('__pycache__','*.jar','*.class'))
 for p in (ROOT/'tests').glob('test_pcm4_hook.c'):
  (source/'tests').mkdir(exist_ok=True);shutil.copy2(p,source/'tests'/p.name)
 p=ROOT/'private/releases/pcm4-stage6-stage7-source.zip';zip_tree(source,p);archives.append(p)
 report['archives']={p.name:sha(p) for p in archives}
 (ROOT/'private/releases/SHA256SUMS-stage6-stage7.txt').write_text(''.join(sha(p)+'  '+p.name+'\n' for p in archives))
 (BUILD/'package-verification.json').write_text(json.dumps(report,indent=2)+'\n')
 print(json.dumps(report,indent=2))

if __name__=='__main__':main()
