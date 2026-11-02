#!/usr/bin/env python3
"""Add original PCM4 GEM actions to an existing, NON-update M.I.B. SD tree.

Does not connect to a vehicle or install anything on one. Existing menu is backed
up byte-for-byte. The prepared SD includes private integration files: keep private.
"""
import argparse
import hashlib
from pathlib import Path
import shutil

ROOT = Path(__file__).resolve().parents[1]
MARKER = '# BEGIN PCM4 PROJECT TEST MENU v1'
ACTIONS = [
    ('stage0', 'Stage0 - native mock tests'),
    ('baseline-nav', 'Stage1 - collect STOCK NAV page'),
    ('baseline-other', 'Stage1 - collect OTHER page'),
    ('baseline-carplay', 'Stage1 - collect STOCK wired CarPlay'),
    ('stage2', 'Stage2 - pattern + cluster context + restore'),
    ('preflight', 'Stage3 - read-only installation preflight'),
    ('backup', 'BACKUP originals to SD (before installing)'),
    ('backup-export', 'EXPORT installation recovery backup to SD'),
    ('backup-verify', 'VERIFY saved recovery backup'),
    ('install', 'Stage3 - INSTALL DISABLED (app RW then RO)'),
    ('probe', 'Stage3 - J9 loading probe'),
    ('enable', 'Stage4 - ENABLE, then manually restart PCM'),
    ('stage4', 'Stage4 - START renderer after restart'),
    ('collect-enabled', 'Stage4 - collect enabled evidence'),
    ('stage5-enable', 'Stage5 - AUTO renderer, then restart PCM'),
    ('stage5-disable', 'Stage5 - STOP automatic renderer / release'),
    ('cluster-card', 'Cluster view - MAP + TURN CARD (default)'),
    ('cluster-map', 'Cluster view - MAP ONLY'),
    ('cluster-instruction', 'Cluster view - INSTRUCTION CARD ONLY'),
    ('cluster-speed-on', 'Speed limit - ON'),
    ('cluster-speed-off', 'Speed limit - OFF'),
    ('cluster-eta-on', 'Arrival info (ETA) - ON'),
    ('cluster-eta-off', 'Arrival info (ETA) - OFF'),
    ('cluster-turn-left', 'Turn card - LEFT'),
    ('cluster-turn-top', 'Turn card - TOP'),
    ('cluster-turn-right', 'Turn card - RIGHT'),
    ('cluster-turn-auto', 'Turn card - AUTOMATIC (default)'),
    ('restore-stage4', 'Stage4 - RESTORE originals (UNINSTALL)'),
    ('restore-stage5', 'Stage5 - RESTORE originals (UNINSTALL)'),
    ('stop', 'STOP tests / DISABLE - then restart PCM'),
    ('status', 'STATUS / last action result'),
    ('restore', 'RESTORE original files (app RW then RO)'),
]

def prepare(sd, controlled, integration, approved=False, stage4_approved=False):
    sd, controlled, integration = [Path(p).resolve() for p in (sd, controlled, integration)]
    menu = sd / 'esd/Launcher-sda0.esd'
    if not menu.is_file():
        raise ValueError('Existing M.I.B. SD1 menu esd/Launcher-sda0.esd required')
    # An AIO firmware SD may auto-flash on insertion. Never extend it for tests.
    if any((sd / name).exists() for name in ('metainfo2.txt', 'metainfo2_orig.txt', 'Swdlautorun.txt', 'MMX2', 'MMX')):
        raise ValueError('Use a separate runtime-only M.I.B. SD, not a firmware/update card; consult gem/README.md')
    old = menu.read_bytes()
    if stage4_approved and not approved:
        raise ValueError('Stage4 approval also requires reviewed Stage0/1 profile')
    if MARKER.encode() in old or b'screen PCM4_tests ' in old:
        raise ValueError('PCM4 menu already present; refusing duplicate preparation')
    target = sd / 'pcm4-tests'
    backup = menu.with_name(menu.name + '.before-pcm4')
    if target.exists() or backup.exists():
        raise ValueError('Existing project folder or menu backup; use a fresh SD copy')
    entry_wrappers = [sd / 'esd/scripts' / ('pcm4-' + name + '.sh')
                      for name in ['diagnostic', 'commandcheck'] + [name for name, _ in ACTIONS]]
    if any(path.exists() for path in entry_wrappers):
        raise ValueError('Existing PCM4 entry wrappers; use a fresh SD copy')
    mib_wrappers = [sd / 'mod' / name for name in ('custom.sh', 'command.sh')]
    if any(path.exists() for path in mib_wrappers):
        raise ValueError('Existing M.I.B. custom module; preserve it and use a fresh SD copy')
    for folder, required in [(controlled, ['run-mock-tests.sh', 'collect.sh', 'health.sh', 'bin/diag-stdio.so', 'bin/pcm4-render-test', 'media/pattern.pc4t']),
                             (integration, ['install.sh', 'control.sh', 'manifest', 'pcm4-verify', 'supervisor.sh', 'pcm4-projection-runtime'])]:
        for name in required:
            if not (folder / name).is_file():
                raise ValueError('Missing package file: ' + str(folder / name))
        # Check package identities before copying anything; ignore no listed entries.
        for row in (folder / 'SHA256SUMS').read_text().splitlines():
            digest, name = row.split('  ', 1)
            path = (folder / name).resolve()
            if folder not in path.parents or hashlib.sha256(path.read_bytes()).hexdigest() != digest:
                raise ValueError('Package checksum/path failure: ' + name)
    target.mkdir()
    try:
        shutil.copytree(controlled, target / 'controlled')
        shutil.copytree(integration, target / 'integration')
        for name in ('entry.sh', 'sd-rw.sh', 'check-commands.sh', 'action.sh', 'dispatch.sh', 'pattern-context.sh', 'README.md'):
            shutil.copy2(ROOT / 'gem' / name, target / name)
        probe = ROOT / 'controlled-test/bin/sdprobe.exe'
        if not probe.is_file():
            raise ValueError('Build and validate the QNX SD probe before preparing this menu revision')
        shutil.copy2(probe, target / 'sdprobe.exe')
        (target / 'sdprobe.exe').chmod(0o755)
        helper = ROOT / 'controlled-test/bin/pcm4tools.exe'
        if not helper.is_file():
            raise ValueError('Build and validate pcm4tools.exe before preparing this menu')
        shutil.copy2(helper, target / 'pcm4tools.exe')
        (target / 'pcm4tools.exe').chmod(0o755)
        for name in ('LICENSE', 'NOTICE.md'):
            shutil.copy2(ROOT / name, target / name)
        for name in ('BACKUP_RESTORE.md', 'STAGE5_AUTOSTART.md'):
            shutil.copy2(ROOT / 'integration' / name, target / name)
        for action, _ in ACTIONS:
            wrapper = target / (action + '.sh')
            wrapper.write_text('#!/bin/sh\nexec /bin/sh /net/mmx/fs/sda0/pcm4-tests/action.sh ' + action + '\n')
            wrapper.chmod(0o755)
        scripts = sd / 'esd/scripts'
        scripts.mkdir(exist_ok=True)
        (sd / 'mod').mkdir(exist_ok=True)
        for path in mib_wrappers:
            shutil.copy2(ROOT / 'gem' / path.name, path)
            path.chmod(0o755)
        for action in ['diagnostic', 'commandcheck'] + [name for name, _ in ACTIONS]:
            wrapper = scripts / ('pcm4-' + action + '.sh')
            wrapper.write_text('#!/bin/sh\n/bin/sh /net/mmx/fs/sda0/pcm4-tests/entry.sh ' + ('sdcheck' if action == 'diagnostic' else action) + '\n')
            wrapper.chmod(0o755)
        if approved:
            (target / 'stage2-reviewed').write_text('Owner approved Stage0/1 evidence and fixed output0/layer60/448x448 profile.\n')
        if stage4_approved:
            (target / 'stage4-reviewed').write_text('Owner reviewed successful on-car Stage4 loading, handover and recovery.\n')
        fragment = '\n' + MARKER + '\nscreen PCM4_tests main\n\n'
        fragment += 'keyValue\n    value String sys 0x00000000 0\n    label "EXPERIMENTAL - NOT TESTED ON A CAR. KEEP SD INSERTED."\n    poll 0\n\n'
        fragment += 'script\n    value sys 1 0x0100 "/net/mmx/fs/sda0/esd/scripts/pcm4-diagnostic.sh"\n    label "SD CHECK r7-menu3 - no projection tests"\n\n'
        if (scripts / 'individual.sh').is_file():
            fragment += 'script\n    value sys 1 0x0100 "/net/mmx/fs/sda0/esd/scripts/individual.sh"\n    label "REMOUNT SD1 + WRITE CHECK r8-menu20"\n\n'
        fragment += 'script\n    value sys 1 0x0100 "/net/mmx/fs/sda0/esd/scripts/pcm4-commandcheck.sh"\n    label "COMMAND CHECK r8-menu20 - no projection tests"\n\n'
        groups = [
            ('PCM4_Stage0', ['stage0']),
            ('PCM4_Stage1', ['baseline-nav', 'baseline-other', 'baseline-carplay']),
            ('PCM4_Stage2', ['stage2']),
            ('PCM4_Stage3', ['preflight', 'install', 'probe']),
            ('PCM4_Backup', ['backup', 'backup-export', 'backup-verify']),
            ('PCM4_Stage4', ['enable', 'stage4', 'collect-enabled', 'status', 'stop', 'restore-stage4']),
            ('PCM4_Stage5', ['stage5-enable', 'collect-enabled', 'status', 'stage5-disable', 'restore-stage5']),
            ('PCM4_Cluster_View', ['cluster-card', 'cluster-map', 'cluster-instruction', 'cluster-speed-on', 'cluster-speed-off', 'cluster-eta-on', 'cluster-eta-off', 'status']),
            ('PCM4_Turn_Card', ['cluster-turn-left', 'cluster-turn-top', 'cluster-turn-right', 'cluster-turn-auto', 'status']),
            ('PCM4_Stop_Status_Restore', ['stop', 'status', 'restore']),
        ]
        labels = dict(ACTIONS)
        for screen, actions in groups:
            fragment += 'screen ' + screen + ' PCM4_tests\n\n'
            for action in actions:
                fragment += ('script\n    value sys 1 0x0100 "/net/mmx/fs/sda0/esd/scripts/pcm4-' + action + '.sh"\n'
                             '    label "' + labels[action] + '"\n\n')
        fragment += '# END PCM4 PROJECT TEST MENU v1\n'
        (target / 'pcm4-menu.esd').write_text(fragment)
        backup.write_bytes(old)
        menu.write_bytes(old + fragment.replace('\n', '\r\n').encode())
    except BaseException:
        for path in entry_wrappers + mib_wrappers:
            path.unlink(missing_ok=True)
        # Restore SD-only preparation changes. Never remove pre-existing data.
        menu.write_bytes(old)
        if backup.exists(): backup.unlink()
        shutil.rmtree(target)
        raise
    print('Prepared private SD tree:', sd)
    print('Menu backup:', backup)
    print('Live graphics/install gate:', 'APPROVED' if approved else 'LOCKED (Stage0/1 only)')
    print('Stage5 automatic-start gate:', 'APPROVED' if stage4_approved else 'LOCKED (Stage4 vehicle review required)')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--sd-root', type=Path, required=True)
    parser.add_argument('--controlled', type=Path, required=True)
    parser.add_argument('--integration', type=Path, required=True)
    parser.add_argument('--approve-reviewed-profile', action='store_true',
                        help='Only AFTER Stage0 passes and returned Stage1 topology/identities have been reviewed; approves fixed /armle/lib path')
    parser.add_argument('--approve-stage4-autostart', action='store_true',
                        help='Only AFTER successful on-car Stage4 loading, handover and recovery review')
    args = parser.parse_args()
    prepare(args.sd_root, args.controlled, args.integration, args.approve_reviewed_profile, args.approve_stage4_autostart)

if __name__ == '__main__':
    main()
