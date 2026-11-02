#!/usr/bin/env python3
"""Audit PCM4 runtime command availability using normal MU1476 images only.
Private extraction and JSON report; never executes vendor binaries.
"""
import hashlib
import json
from pathlib import Path
import stat
from inspect_qnx6 import QNX6
from check_qnx_target import inspect
from compare_audi_interfaces import symbols

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT/'private/command-audit-20261031'
COMMANDS = 'sh on uname mkdir cat cp mv rm chmod sleep tail dirname df awk sed pidin ls mount sync'.split()


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    sources = {}
    for label, inventory, image in [
        ('stage1', 'private/analysis/mu1476-geometry/stage1-50-inventory.json',
         'private/analysis/mu1476-geometry/stage1-50.bin'),
        ('mifs', 'private/analysis/mu1476-aio-mifs50/inventory.json',
         'private/analysis/mu1476-aio-mifs50/imagefs.bin')]:
        meta = json.loads((ROOT/inventory).read_text())
        raw = (ROOT/image).read_bytes()
        for entry in meta['entries']:
            if stat.S_ISREG(entry['mode']):
                at = meta.get('offset', 0) + entry['offset']
                data = raw[at:at+entry['size']]
                assert len(data) == entry['size']
                if 'sha256' in entry:
                    assert hashlib.sha256(data).hexdigest() == entry['sha256']
                sources.setdefault('/'+entry['name'], (label, data, entry['mode']))
    appmeta = json.loads((ROOT/'private/analysis/mu1476-aio-app50/inventory.json').read_text())
    q = QNX6(Path(appmeta['source']))
    nodes = dict(q.walk())
    def appdata(path):
        node = nodes[path]
        if stat.S_ISLNK(node['mode']):
            target = q.content(node).decode().rstrip('\0')
            assert '/' not in target and target not in ('.', '..')
            return appdata(str(Path(path).parent/target))
        return q.content(node), node['mode']
    for entry in appmeta['entries']:
        path = entry['path']
        if path.startswith(('armle/usr/bin/', 'armle/lib/', 'armle/usr/lib/', 'eso/bin/apps/')) and not stat.S_ISDIR(entry['mode']):
            # Defer app extraction until needed.
            sources.setdefault('/mnt/app/'+path, ('app', path, entry['mode']))
    sources['/bin/sh'] = sources['/bin/ksh']
    def extract(path):
        label, value, mode = sources[path]
        data = appdata(value)[0] if isinstance(value, str) else value
        dest = OUT/'files'/path.lstrip('/')
        dest.parent.mkdir(parents=True, exist_ok=True)
        dest.write_bytes(data)
        return dest, mode
    libcache = {}
    def library(name):
        if name not in libcache:
            candidates = ['/proc/boot/'+name, '/lib/'+name, '/mnt/app/armle/lib/'+name,
                          '/mnt/app/armle/usr/lib/'+name]
            path = next(p for p in candidates if p in sources)
            file, _ = extract(path)
            libcache[name] = (file, set(symbols(file)))
        return libcache[name]
    def check(file):
        result = inspect(file)
        # Shared mock libraries resolve libc imports in their loading test process.
        provided = set(library('libc.so.3')[1])
        pending = list(result['needed'])
        deps = {}
        while pending:
            name = pending.pop()
            if name in deps:
                continue
            lib, exports = library(name)
            deps[name] = hashlib.sha256(lib.read_bytes()).hexdigest()
            provided.update(exports)
            pending.extend(inspect(lib)['needed'])
        result['dependency_closure'] = deps
        result['missing_imports'] = sorted(set(result['strong_imports'])-provided)
        result['pass'] = (not result['missing_imports'] and result['flags'] >> 24 == 5
                          and not result['flags'] & 0x400
                          and result['interpreter'] in (None, '/usr/lib/ldqnx.so.2'))
        return result
    rows = {}
    search = ['/proc/boot/', '/bin/', '/usr/bin/', '/sbin/', '/usr/sbin/',
              '/mnt/app/armle/bin/', '/mnt/app/armle/sbin/',
              '/mnt/app/armle/usr/bin/', '/mnt/app/armle/usr/sbin/']
    for name in COMMANDS:
        path = next(p+name for p in search if p+name in sources)
        file, mode = extract(path)
        rows[name] = dict(path=path, executable=bool(mode & 0o111), **check(file))
        assert rows[name]['executable'] and rows[name]['pass'], rows[name]
    helpers = {}
    image = ROOT/'private/releases/pcm4-gem-r7-menu10-sd/pcm4-tests'
    files = list((image/'controlled/bin').rglob('*')) + list((image/'integration').iterdir())
    files += [ROOT/'controlled-test/bin/pcm4tools.exe', ROOT/'controlled-test/bin/sdprobe.exe']
    for file in files:
        if file.is_file() and file.name != 'dio_manager' and file.read_bytes()[:4] == b'\x7fELF':
            helpers[str(file.relative_to(ROOT))] = check(file)
            assert helpers[str(file.relative_to(ROOT))]['pass'], helpers[str(file.relative_to(ROOT))]
    removed = {name: [path for path in sources if Path(path).name == name]
               for name in ['date', 'rmdir', 'tr', 'cmp', 'printf']}
    optional = {}
    for runtime, source in [('/eso/bin/apps/dmdt', '/mnt/app/eso/bin/apps/dmdt'), ('/ifs/jre/bin/j9', '/ifs/jre/bin/j9')]:
        file, mode = extract(source)
        optional[runtime] = dict(executable=bool(mode & 0o111), **inspect(file), runtime_verified=False)
    report = dict(optional_tool_files=optional, normal_runtime_commands=rows, packaged_elf=helpers,
                  removed_external_dependencies=removed,
                  builtins='echo read trap wait kill command unset test [ : set shift exec exit cd pwd export false'.split(),
                  optional_tools={'/eso/bin/apps/dmdt': 'Stage1 read-only queries; guarded with -x',
                                  '/ifs/jre/bin/j9': 'Stage3 deliberate class-loading probe; vehicle execution pending'},
                  vehicle_runtime_verified=False,
                  limitations='Offline path/ELF/import checks do not prove runtime mounts, command option behavior, Qnet or vehicle functionality. Run COMMAND CHECK r7-menu10 first.')
    (OUT/'report.json').write_text(json.dumps(report, indent=2)+'\n')
    print(f'PASS: {len(rows)} normal-runtime commands; {len(helpers)} packaged ELF files. Report: {OUT}/report.json')

if __name__ == '__main__':
    main()
