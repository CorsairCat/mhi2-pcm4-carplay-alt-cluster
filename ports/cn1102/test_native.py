"""Offline JP POG24 tests with an owner-supplied collector export. No target deployment."""
import hashlib
import os
from pathlib import Path
import subprocess
import sys
import tempfile

S = Path(__file__).resolve().parent
A = S.parents[1]
N = A/'native'
PATCHERS = A/'gpl-source/patchers'
sys.path.insert(0, str(PATCHERS))
sys.path.insert(0, str(A/'tools'))
import btstack_patcher_pcm4_mu1476 as bt
import si_wireless_patcher as si
import prepare_pcm4_loader as dio

def require(ok, detail):
    if not ok:
        raise ValueError(detail)

def run(*args, cwd, env=None, expect=()):
    child = subprocess.run(args, cwd=cwd, env=env, stdout=subprocess.PIPE,
                           stderr=subprocess.STDOUT, text=True, timeout=100)
    if child.returncode or any(needle not in child.stdout for needle in expect):
        raise RuntimeError(child.stdout[-2400:])

def route_integration(tmp,deps,cc):
    tree=deps/'rgi'
    commit=subprocess.check_output(['git','-C',tree,'rev-parse','HEAD'],text=True).strip()
    require(commit=='a76f46935a3047b9b3c1928cd58731a80218fbf7','RGI source version')
    hook=A/'gpl-source/hook/hook'
    base=tree/'hook'
    work=tmp/'mock'
    work.mkdir()
    run(*cc,'-DRGD_INTEGRATION','-DRGD_HOST_TEST',f'-DRGD_DIR="{work}"',f'-DRGD_DEV_FMT="{work}/ipod%d"',
        '-I',hook,'-I',base/'framework','-I',base,'-I',base/'routeguidance',
        'test_pcm4_iap2_rgd.c','pcm4_iap2_rgd.c','pcm4_iap2_rgd_core.c',hook/'routeguidance/rgd_hook.c',
        base/'routeguidance/rgd_tlv.c',base/'framework/iap2_protocol.c','-o',tmp/'route',cwd=A/'wireless-us/iap2')
    run(tmp/'route',cwd=work,expect=['integration: ok','all ok'])

def test_native(export, deps, integration=False):
    profile=(N/'profiles/jp1102.h').read_text()
    for lib,macro in [('libnvss_video.so','NVSS'),('libairplay.so','AIRPLAY')]:
        digest=hashlib.sha256((export/lib).read_bytes()).hexdigest()
        require(f'#define PCM4_CFG_{macro}_HASH "{digest}"' in profile,lib)
    stock=(export/'dio_manager').read_bytes()
    require(hashlib.sha256(stock).hexdigest()=='6595dfe602b68e2aaf0b268562575f0484e605037576b9998aa197fc9560b33a','CN stock DIO identity')
    require(len(dio.patch(stock))==len(stock),'DIO loader length')
    integrator=export/'smartphone_integrator'
    require(hashlib.sha256(integrator.read_bytes()).hexdigest()==si.PCM4_CN_POG24_MU1102_SI_SHA256,'CN SI identity')
    bt_data=(export/'btstack').read_bytes()
    require(hashlib.sha256(bt_data).hexdigest()=='96ca5e2fb2647b5d7be872659df42808081e16e0ead13af4f40cc8dfc8b155e3','CN Bluetooth identity')
    b,err=bt.resolve_btstack(bt_data)
    require(b is not None and len(b['sdk'])==21 and len(b['plt'])==13,err or 'BT symbol set')
    info,err=si.resolve_si(integrator.read_bytes())
    require(info is not None and len(info['hooks'])==6,err or 'SI layout')
    require(hashlib.sha256((deps/'si_protocol.h').read_bytes()).hexdigest()==
            '2f58bebccba8e4eca7e7db7c455f97dbd674c3c9ae40a7de206610b3f856a89b','si_protocol.h')
    with tempfile.TemporaryDirectory() as work:
        tmp=Path(work)
        cc=['clang','-std=c11','-D_DARWIN_C_SOURCE','-D_GNU_SOURCE']
        (tmp/'pause.c').write_text('#include "pcm4_jp_pause.h"\nint main(void){return pcm4_jp_paused("level")?0:1;}\n')
        run(*cc,'-I',N,'pause.c','-o',tmp/'pause',cwd=tmp)
        for pattern in (b'0',b'0\n',b'0\r\n',b'00',b'01',b'0\n1',b'',b'1',None):
            if pattern is None:(tmp/'level').unlink()
            else:(tmp/'level').write_bytes(pattern)
            expect=0 if pattern in [b'0',b'0\n',b'0\r\n'] else 1
            require(subprocess.run([tmp/'pause'],cwd=tmp).returncode==expect,('RAM pause',pattern))
        panel_flags=cc+['-O2','-DPCM4_HOST_TEST','-I',N,'-ffunction-sections']
        link=['-Wl,-dead_strip'] if sys.platform=='darwin' else ['-Wl,--gc-sections']
        for mode in [[],['-DPCM4_JP_DYNAMIC_SCENES'],['-DPCM4_STAGE6_DB']]:
            flags=panel_flags+mode+['-include',N/'profiles/jp1102.h']
            run(*flags,*link,S/'test_panel.c',N/'pcm4_mu1476_display.c',N/'pcm4_identity.c','-o',tmp/'panel',cwd=tmp)
            run(tmp/'panel',export/'libairplay.so',export/'libnvss_video.so',cwd=tmp,expect=['PASS: JP 971'])
        for prof in ['jp1102','eu']:
            run(*panel_flags,'-DPCM4_HOOK_TEST','-DPCM4_STAGE6_DB','-include',N/f'profiles/{prof}.h',
                '-fsyntax-only',N/'pcm4_projection_runtime.c',N/'pcm4_airplay_hook.c',cwd=tmp)
        run(*cc,'test_dio_symbols.c','-o',tmp/'dio',cwd=A/'gpl-source/hook/wireless/receiver_bridge')
        # CN stock dio_manager (6595dfe6...) stays unmodified for wired; wireless uses car-proven MU1101 (17bde898...).
        import zipfile
        base_zip=Path(os.environ.get('CN1102_BASE_ZIP', str(Path(os.environ.get('CN1102_LAB', str(Path.home() / 'cn1102-build'))) / 'private/releases/pcm4-wireless-carplay-v0.8.5-rc3-universal-sd.zip')))
        mu1101_dio=tmp/'dio_mu1101'
        with zipfile.ZipFile(base_zip) as bz:
            mu1101_dio.write_bytes(bz.read('pcm4-select/profiles/mu1101/files/pcm4-wireless/wireless/dio_manager'))
        require(hashlib.sha256(mu1101_dio.read_bytes()).hexdigest()=='17bde8987c03df05f2151f29c8457ea2bc612e9213070170ea069d5466363cd5','MU1101 wireless DIO identity')
        run(tmp/'dio','MU1101='+str(mu1101_dio),cwd=tmp,
            expect=['PASS MU1101','1 firmwares + 4 negative guards'])
        # Use the shared US ABI fixture slot. Do not treat a skipped image as a pass.
        (tmp/'us').mkdir()
        for f in ['ipod-drvr-iap2.so','mm-ipod']:
            (tmp/'us'/f).symlink_to(export/f)
        run(*cc,'test_pcm4_iap2_rgd.c','pcm4_iap2_rgd_core.c','-o',tmp/'iap2',cwd=A/'wireless-us/iap2')
        run(tmp/'iap2',tmp,cwd=tmp,expect=['image us: ok (mu1476)','link: ok','misc: ok','all ok'])
        run(*cc,'-DPV_NO_MAIN','-I../vdata','test_pcm4_iap2_vehicle.c','pcm4_iap2_vehicle.c',
            '-o',tmp/'vehicle',cwd=A/'wireless-us/iap2')
        run(tmp/'vehicle',cwd=tmp,expect=['pcm4_iap2_vehicle: ok'])
        run(*cc,'test_pcm4_vdata.c','pcm4_vdata.c','-lm','-o',tmp/'vdata',cwd=A/'wireless-us/vdata')
        run(tmp/'vdata',cwd=tmp,expect=['20000 random frames','PAACD/PAGCD ok'])
        if integration:
            route_integration(tmp,deps,cc)
        env=dict(os.environ,CPATH=str(deps),SI_STOCK_IMAGES='CN1102='+str(integrator),SI_PATCHER_DIR=str(PATCHERS))
        run(sys.executable,'-B',A/'gpl-source/si-adapter/test_si_guard_layout.py',cwd=A,env=env,
            expect=['CN1102: listener connect slot','69 checks passed'])
    return dict(bt_sdk=len(b['sdk']),bt_plt=len(b['plt']),si_hooks=len(info['hooks']),si_checks=69,
                dio_negative_checks=4,iap2_abi='mu1476',panel_modes=['initial-map','dynamic-scenes','production-db'],
                host_syntax=['jp1102','eu'],wired_vehicle_data=True,vdata_random_frames=20000,
                route_loopback='passed' if integration else 'not run')

if __name__=='__main__':
    if len(sys.argv)<3 or sys.argv[3:] not in ([],['--loopback']):
        raise SystemExit('Usage: test_native.py EXPORT_DIR DEPENDENCIES_DIR [--loopback]')
    print(test_native(*(Path(a).resolve() for a in sys.argv[1:3]),integration=len(sys.argv)==4))
