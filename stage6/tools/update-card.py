#!/usr/bin/env python3
"""Add only Stage6/7 files and append their menu; preserve all existing SD data."""
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess

ROOT=Path(__file__).resolve().parents[2]
BUILD=ROOT/'private/releases/stage6-db-build'
SOURCE=ROOT/'private/releases/pcm4-gem-r9-stage6-stage7-sd'
BASE=ROOT/'private/releases/pcm4-gem-r8-menu20-cluster-options-sd'
CARD=Path('/Volumes/PATCH')
BEGIN=b'# BEGIN PCM4 STAGE6 STAGE7 MENU v1'
def sha(p):return hashlib.sha256(p.read_bytes()).hexdigest()
def inventory():
    rows={}
    for folder in ['apps','esd','pcm4-tests']:
        for p in (CARD/folder).rglob('*'):
            if p.is_file():rows[p.relative_to(CARD).as_posix()]=sha(p)
    for p in CARD.iterdir():
        if p.is_file() and not p.name.startswith('.'):rows[p.name]=sha(p)
    return rows
def main():
    assert CARD.is_dir() and (CARD/'pcm4-tests/integration/manifest').is_file(),'PATCH test card absent'
    assert (CARD/'pcm4-tests/integration/manifest').read_bytes()==(BASE/'pcm4-tests/integration/manifest').read_bytes(),'Different Stage5 release; preserve and inspect'
    previous=inventory();before=BUILD/'sd-before-inventory.json'
    if before.exists():
        original=json.loads(before.read_text())
        for name,expected in original.items():
            if name!='esd/Launcher-sda0.esd':assert previous.get(name)==expected,('Existing SD file changed',name)
    else:
        before.write_text(json.dumps(previous,indent=2)+'\n');original=previous
    backup=BUILD/'sd-before-menu'
    backup.mkdir(exist_ok=True)
    launcher=CARD/'esd/Launcher-sda0.esd'
    if not (backup/'Launcher-sda0.esd').exists():shutil.copy2(launcher,backup/'Launcher-sda0.esd')
    old_menu=(backup/'Launcher-sda0.esd').read_bytes()
    changes=[]
    for src in sorted(SOURCE.rglob('*')):
        if not src.is_file():continue
        rel=src.relative_to(SOURCE);target=CARD/rel
        if rel.as_posix()=='esd/Launcher-sda0.esd':
            fragment=(SOURCE/'pcm4-tests/stage6-stage7-menu.esd').read_bytes()
            newline=b'\r\n' if b'\r\n' in old_menu else b'\n'
            desired=old_menu+newline+fragment.replace(b'\n',newline)
            assert BEGIN not in old_menu,'Original menu already contained a different Stage6/7 overlay'
            current=target.read_bytes()
            assert current in (old_menu,desired),'Launcher changed; refuse overwrite'
        elif (BASE/rel).is_file():
            assert target.is_file() and target.read_bytes()==src.read_bytes(),('Stage5 file differs',str(rel))
            continue
        else:
            desired=src.read_bytes()
            if target.exists():
                assert target.is_file() and target.read_bytes()==desired,('Conflicting added file',str(rel))
                continue
        if target.exists() and target.read_bytes()==desired:continue
        target.parent.mkdir(parents=True,exist_ok=True)
        pending=target.with_name(target.name+'.stage67-new')
        assert not pending.exists(),('Interrupted staging file',str(pending))
        with pending.open('xb') as f:f.write(desired);f.flush();os.fsync(f.fileno())
        pending.chmod(src.stat().st_mode&0o777)
        assert pending.read_bytes()==desired
        pending.replace(target);changes.append(rel.as_posix())
    subprocess.run(['sync'],check=True)
    after=inventory()
    for name,expected in original.items():
        if name!='esd/Launcher-sda0.esd':assert after.get(name)==expected,('Existing file changed',name)
    assert launcher.read_bytes().startswith(old_menu)
    for src in SOURCE.rglob('*'):
        if src.is_file() and src.relative_to(SOURCE).as_posix()!='esd/Launcher-sda0.esd':assert sha(CARD/src.relative_to(SOURCE))==sha(src)
    report={'card':str(CARD),'stage5_files_preserved':True,'existing_non_menu_files_preserved':len(original)-1,
            'original_launcher_prefix_preserved':True,'existing_logs_and_recovery_backups_preserved':True,
            'changed_or_added_files':changes,'new_menu_actions':25,'ejected':False,'vehicle_tested':False}
    (BUILD/'sd-verification.json').write_text(json.dumps(report,indent=2)+'\n')
    print(json.dumps({k:v for k,v in report.items() if k!='changed_or_added_files'},indent=2))
    print('Added/extended files:',len(changes))
if __name__=='__main__':main()
