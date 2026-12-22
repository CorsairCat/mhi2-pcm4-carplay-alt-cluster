"""Exercise the actual Stage6 action script on an isolated host filesystem."""
import hashlib
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import threading
import time

ROOT = Path(__file__).resolve().parents[3]
BASELINE = ROOT / 'private/releases/pcm4-mu1476-integration-r8-menu20-cluster-options'

def digest(p):
    return hashlib.sha256(p.read_bytes()).hexdigest()

with tempfile.TemporaryDirectory(prefix='pcm4-stage6-install-') as temporary:
    work = Path(temporary)
    bundle = work / 'pcm4-tests'
    shutil.copytree(BASELINE, bundle / 'integration')
    stage = bundle / 'stage6'
    stage.mkdir()
    shutil.copy2(ROOT / 'wired/installer/action.sh', stage / 'action.sh')
    shutil.copytree(ROOT / 'wired/installer/safe-area', stage / 'safe-area')
    (stage / 'pcm4-cluster-addon-stage6.jar').write_bytes(b'stage6-java-fixture')
    (stage / 'libpcm4-carplay-stage6.so').write_bytes(b'stage6-native-fixture')
    (stage / 'payload.manifest').write_text(''.join(
        name + '|' + digest(stage / name) + '\n' for name in
        ('pcm4-cluster-addon-stage6.jar', 'libpcm4-carplay-stage6.so')))
    page = bundle / 'stage7'
    page.mkdir()
    pagejar = page / 'pcm4-cluster-addon-stage7.jar'
    pagejar.write_bytes(b'stage7-java-fixture')
    (page / 'payload.manifest').write_text(pagejar.name + '|' + digest(pagejar) + '\n')
    verify = bundle / 'integration/pcm4-verify'
    subprocess.run(['clang', '-std=c99', '-Wall', '-Wextra', '-Werror', '-Inative',
                    'native/pcm4_identity.c', 'native/pcm4_verify.c', '-o', str(verify)],
                   cwd=ROOT, check=True)
    unit = work / 'unit'
    (unit / 'tmp').mkdir(parents=True)
    state = bundle / 'state'
    state.mkdir()
    rows = []
    control = bundle / 'integration/control.sh'
    # Run the actual enable/auto-enable shell body against the isolated root.
    control.write_text(control.read_text().replace('base=/mnt/app/root/pcm4-projection',
                      'base=' + str(unit / 'mnt/app/root/pcm4-projection')).replace(
                      '/tmp/pcm4-',str(unit / 'tmp/pcm4-')))
    for line in (bundle / 'integration/manifest').read_text().splitlines():
        name, target, mode, expected, original = line.split('|')
        if name in ('pcm4-verify', 'control.sh'):
            expected = digest(bundle / 'integration' / name)
        rows.append((name, target, mode, expected, original))
        destination = unit / target.lstrip('/')
        destination.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(bundle / 'integration' / name, destination)
    (bundle / 'integration/manifest').write_text(''.join('|'.join(row) + '\n' for row in rows))
    app = unit / 'mnt/app/root/pcm4-projection'
    jar = unit / 'mnt/app/eso/hmi/lsd/jars/pcm4-cluster-addon.jar'
    hook = app / 'libpcm4-carplay.so'
    legacy = app / 'cluster-view'
    legacy.write_text('card-only\n')
    originals = {unit / row[1].lstrip('/'): (unit / row[1].lstrip('/')).read_bytes() for row in rows}
    env = dict(os.environ, PCM4_STAGE6_ROOT=str(unit), PCM4_STAGE6_TEST='1')

    def run(action, okay=True, environment=env):
        command = action if action.startswith('stage7-') else 'stage6-' + action
        result = subprocess.run(['sh', str(stage / 'action.sh'), command],
                                env=environment, text=True, capture_output=True, timeout=25)
        if okay and result.returncode:
            raise AssertionError(result.stdout + result.stderr)
        if not okay:
            assert result.returncode, result.stdout
        return result

    run('status')
    # Calibration writes are atomic preferences, without touching binaries/DB.
    run('safe-tall')
    assert (app / 'safe-area.conf').read_text() == 'PCM4SAFE1\n104 44 240 360\nEND1\n'
    run('safe-status')
    run('safe-default')
    assert (app / 'safe-area.conf').read_text() == 'PCM4SAFE1\n104 44 240 360\nEND1\n'
    custom = stage / 'safe-area/custom.conf'
    for text in ['PCM4SAFE1\n0 0 448 448\nEND1\n', 'PCM4SAFE1\n104 44 0 360\nEND1\n',
                 'PCM4SAFE1\n104 44 9999999999 360\nEND1\n', 'PCM4SAFE1\n104 44 240 360\nEND1\nextra\n']:
        custom.write_text(text)
        run('safe-custom', okay=False)
        assert (app / 'safe-area.conf').read_text() == 'PCM4SAFE1\n104 44 240 360\nEND1\n'
    custom.write_text('PCM4SAFE1\n104 44 240 360\nEND1\n')
    run('safe-custom')
    assert (app / 'safe-area.conf').read_text() == custom.read_text()
    assert all(path.read_bytes() == content for path, content in originals.items())
    (app / 'enabled').touch()
    (app / 'autostart').touch()
    (unit / 'tmp/pcm4-renderer-supervisor.lock').mkdir()
    hook_inode = hook.stat().st_ino
    run('install-test')
    assert hook.stat().st_ino == hook_inode and hook.read_bytes() == originals[hook]
    assert (app / 'enabled').exists() and (app / 'autostart').exists()
    run('install-full', okay=False)  # Actual native replacement still requires quiet.
    run('enable-auto')  # Java-test mode does not require the full DB worker/profile.
    assert (app / 'enabled').exists() and (app / 'autostart').exists()
    (app / 'enabled').unlink()
    (app / 'autostart').unlink()
    (unit / 'tmp/pcm4-renderer-supervisor.lock').rmdir()
    run('enable-auto')  # Also supports enabling the hybrid from disabled startup.
    assert (app / 'enabled').exists() and (app / 'autostart').exists()
    (app / 'enabled').unlink();(app / 'autostart').unlink()
    run('install-full')
    # A full native hook cannot be quietly downgraded during active rendering.
    (app / 'enabled').touch();(app / 'autostart').touch()
    saved_hook=hook.read_bytes();saved_jar=jar.read_bytes()
    run('install-test', okay=False)
    assert hook.read_bytes()==saved_hook and jar.read_bytes()==saved_jar
    (app / 'enabled').unlink();(app / 'autostart').unlink()
    # An existing released Stage6 hook is recognized during upgrade.
    previous = ROOT / 'private/releases/safe-area-build/previous-stage6-hook.so'
    if previous.exists():
        assert digest(previous) == '46a12caa8b274889066ca612c94f6acb85d2168dcd1c308fc2dd2720bf7a2b59'
        hook.write_bytes(previous.read_bytes())
        run('status')
        run('install-full')
        assert hook.read_bytes() == (stage / 'libpcm4-carplay-stage6.so').read_bytes()
    run('restore')
    run('install-test')
    assert jar.read_bytes() == (stage / 'pcm4-cluster-addon-stage6.jar').read_bytes()
    assert hook.read_bytes() == originals[hook]
    assert (app / 'stage6-db-enabled').read_text() == 'java-test\n'
    # Full install is not locked behind a test receipt.

    # Model only the IPC peer here; actual DB behavior is exercised by Java tests.
    stop = threading.Event()
    peer = {'session': '100', 'last': '', 'probe': None, 'actions': []}
    health = unit / 'tmp/pcm4-db-health'
    health.write_text('ready\n')

    def worker():
        request = unit / 'tmp/pcm4-db-request'
        response = unit / 'tmp/pcm4-db-response'
        while not stop.wait(0.01):
            try:
                parts = request.read_text().splitlines()
            except FileNotFoundError:
                continue
            if len(parts) != 5 or parts[0] != 'PCM4DBREQ1' or parts[4] != 'END1' or parts[1] == peer['last']:
                continue
            peer['last'] = parts[1]
            action, argument = parts[2:4]
            peer['actions'].append((action, argument))
            if action == 'probe-write':
                peer['probe'] = argument
                answer = 'OK probe-write'
            elif action == 'probe-read':
                answer = 'OK probe-read' if argument == peer['probe'] else 'ERROR mismatch'
            elif action == 'status':
                answer = 'OK status profile=1346560256 full=' + ('true' if peer.get('full',True) else 'false') + ' loaded=true'
            else:
                answer = 'OK saved'
            response.write_text('PCM4DBRESP1\n' + parts[1] + '\n' + peer['session'] + '\n' + answer + '\nEND1\n')

    thread = threading.Thread(target=worker)
    thread.start()
    try:
        run('probe-write')
        run('probe-read', okay=False)
        assert not (state / 'stage6-db-reviewed').exists()
        peer['session'] = '200'
        run('probe-read')
        assert (state / 'stage6-db-reviewed').read_text().strip() == digest(stage / 'pcm4-cluster-addon-stage6.jar')

        # Interrupt full publication at the hook copy; retain a recovery receipt.
        commands = work / 'commands'
        commands.mkdir()
        wrapper = commands / 'cp'
        wrapper.write_text('#!/bin/sh\ncase "$1" in */libpcm4-carplay-stage6.so) exit 7 ;; esac\nexec /bin/cp "$@"\n')
        wrapper.chmod(0o755)
        failing = dict(env, PATH=str(commands) + ':' + os.environ['PATH'])
        run('install-full', okay=False, environment=failing)
        assert (state / 'stage6-pending').read_text() == 'full\n'
        assert hook.read_bytes() == originals[hook]
        run('install-full')
        assert hook.read_bytes() == (stage / 'libpcm4-carplay-stage6.so').read_bytes()
        assert (app / 'stage6-db-enabled').read_text() == 'full\n'
        run('migrate')
        peer['full']=False
        run('enable-auto', okay=False)
        assert not (app / 'enabled').exists() and not (app / 'autostart').exists()
        peer['full']=True
        run('enable-auto')
        assert (app / 'enabled').exists() and (app / 'autostart').exists()
        (app / 'enabled').unlink();(app / 'autostart').unlink()
        for action in ('override-on', 'override-off', 'cluster-card', 'cluster-map',
                       'cluster-instruction', 'cluster-speed-on', 'cluster-speed-off',
                       'cluster-eta-on', 'cluster-eta-off'):
            run(action)
            assert peer['actions'][-1] == ('setting', action)
        run('unknown-action', okay=False)
    finally:
        stop.set()
        thread.join()

    # Reject unknown installed bytes and corrupt recovery payloads before writes.
    saved = hook.read_bytes()
    hook.write_bytes(b'unknown edit')
    run('restore', okay=False)
    hook.write_bytes(saved)
    recovery = bundle / 'integration/libpcm4-carplay.so'
    data = recovery.read_bytes()
    recovery.write_bytes(b'corrupt recovery')
    run('restore', okay=False)
    recovery.write_bytes(data)
    manifest = stage / 'payload.manifest'
    data = manifest.read_bytes()
    manifest.write_bytes(b'')
    run('restore', okay=False)
    manifest.write_bytes(data)
    run('restore')
    assert not (app / 'stage6-db-enabled').exists()
    assert not (state / 'stage6-pending').exists()
    assert legacy.read_text() == 'card-only\n'
    assert all(path.read_bytes() == value for path, value in originals.items())
    run('stage7-install-test')
    assert hook.read_bytes() == originals[hook]
    assert jar.read_bytes() == pagejar.read_bytes()
    assert (app / 'stage7-page-enabled').read_text() == 'test\n'
    run('stage7-install-add')
    assert hook.read_bytes() == (stage / 'libpcm4-carplay-stage6.so').read_bytes()
    assert (app / 'stage7-page-enabled').read_text() == 'add\n'
    assert (app / 'stage6-db-enabled').read_text() == 'full\n'
    run('stage7-restore-stage6')
    assert not (app / 'stage7-page-enabled').exists()
    assert jar.read_bytes() == (stage / 'pcm4-cluster-addon-stage6.jar').read_bytes()
    run('restore')
    assert all(path.read_bytes() == value for path, value in originals.items())
    print('PASS: live Stage5/Java-test coexistence, hook inode/flags preserved, hybrid/full enable paths, active native downgrade refused, IPC, persistence receipt, interrupted publication/retry, identity refusal and Stage5 recovery')
