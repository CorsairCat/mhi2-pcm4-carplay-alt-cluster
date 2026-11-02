#!/usr/bin/env python3
"""Upgrade only recognized Stage6 files; preserve all unrelated SD data."""
import datetime
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import argparse

ROOT=Path(__file__).resolve().parents[2]
CARD=Path('/Volumes/PATCH')
OLD=ROOT/'private/releases/pcm4-gem-r9-stage6-stage7-sd'
NEW=ROOT/'private/releases/pcm4-gem-r10-safe-area-sd'
BASE=ROOT/'private/releases/pcm4-gem-r8-menu20-cluster-options-sd'
def sha(p):return hashlib.sha256(p.read_bytes()).hexdigest()
def inventory():
    return {p.relative_to(CARD).as_posix():sha(p) for p in CARD.rglob('*')
            if p.is_file() and not any(x.startswith('.') for x in p.relative_to(CARD).parts)}
def main():
    parser=argparse.ArgumentParser();parser.add_argument('--revision',default='r10-safe-area',choices=['r10-safe-area','r11-hybrid-db-test'])
    revision=parser.parse_args().revision
    global OLD,NEW
    if revision=='r11-hybrid-db-test':
        OLD=ROOT/'private/releases/pcm4-gem-r10-safe-area-sd'
        NEW=ROOT/'private/releases/pcm4-gem-r11-hybrid-db-test-sd'
    assert CARD.is_dir(),'PATCH not mounted'
    before=inventory();changes=[]
    # Check every replacement and every packaged hash before writing the card.
    for row in (NEW/'SHA256SUMS-safe-area').read_text().splitlines():
        expected,name=row.split('  ',1);assert sha(NEW/name)==expected,name
    for p in sorted(NEW.rglob('*')):
        if not p.is_file():continue
        rel=p.relative_to(NEW);dest=CARD/rel
        if dest.exists():
            assert dest.is_file(),rel
            if sha(dest)==sha(p):continue
            assert (OLD/rel).is_file() and sha(dest)==sha(OLD/rel),('Unknown changed file',str(rel))
        changes.append(rel)
    for p in BASE.rglob('*'):
        if p.is_file():
            rel=p.relative_to(BASE)
            if rel.as_posix()=='esd/Launcher-sda0.esd':assert (CARD/rel).read_bytes().startswith(p.read_bytes())
            else:assert sha(CARD/rel)==sha(p),('Stage5 differs',str(rel))
    stamp=datetime.datetime.now().strftime('%Y%m%d-%H%M%S-%f')
    backup=ROOT/'private/backups'/('sd-before-safe-area-'+stamp);backup.mkdir(parents=True)
    (backup/'inventory.json').write_text(json.dumps(before,indent=2)+'\n')
    for rel in changes:
        src=CARD/rel
        if src.is_file():
            dest=backup/'files'/rel;dest.parent.mkdir(parents=True,exist_ok=True);shutil.copy2(src,dest)
    for rel in changes:
        src=NEW/rel;dest=CARD/rel;dest.parent.mkdir(parents=True,exist_ok=True)
        pending=dest.with_name(dest.name+'.safe-area-new')
        assert not pending.exists(),pending
        with pending.open('xb') as f:f.write(src.read_bytes());f.flush();os.fsync(f.fileno())
        pending.chmod(src.stat().st_mode&0o777);assert sha(pending)==sha(src)
        pending.replace(dest)
    subprocess.run(['sync'],check=True)
    after=inventory();changed={str(x) for x in changes}
    for name,expected in before.items():
        if name not in changed:assert after[name]==expected,('Unrelated file changed',name)
    for p in NEW.rglob('*'):
        if p.is_file():assert sha(CARD/p.relative_to(NEW))==sha(p),p
    old_menu=OLD/'esd/Launcher-sda0.esd'
    assert (CARD/'esd/Launcher-sda0.esd').read_bytes().startswith(old_menu.read_bytes())
    report={'card':str(CARD),'revision':revision,'backup':str(backup),
            'changed_or_added_files':[str(x) for x in changes],
            'previous_files_preserved':len(before)-sum(str(x) in before for x in changes),
            'stage5_preserved':True,'logs_and_backups_preserved':True,
            'previous_menu_prefix_preserved':True,'new_actions':4,'ejected':False,
            'vehicle_binaries_installed':False,'vehicle_tested':False}
    (ROOT/('private/releases/safe-area-build/sd-'+revision+'.json')).write_text(json.dumps(report,indent=2)+'\n')
    print(json.dumps(report,indent=2))
if __name__=='__main__':main()
