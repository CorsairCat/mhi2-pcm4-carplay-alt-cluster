#!/usr/bin/env python3
"""Read-only MU1476 RGI feasibility audit. No vehicle access or binary mutation.
Consumes extracted firmware and J9 inspection reports; records static evidence,
not runtime support. See docs/research/PCM4_RGI_FEASIBILITY_20261101.md.
"""
import hashlib
import json
from pathlib import Path
import re
import struct
from compare_audi_interfaces import file_offset, symbols

ROOT = Path(__file__).resolve().parents[1]
BASE = ROOT/'private/analysis/pcm4-rgi-feasibility-20261101'
DRIVER = BASE/'app50/files/armle/lib/dll/ipod-drvr-iap2.so'

def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()

def audit():
    data = DRIVER.read_bytes()
    exports = symbols(DRIVER)
    table = exports['iap2_ctrl_msg_table']
    def words(address, count):
        at = file_offset(data,address)
        if file_offset(data,address+count*4-1) != at+count*4-1:
            raise ValueError('Record crosses a LOAD boundary')
        return struct.unpack_from('<'+'I'*count,data,at)
    def string(address):
        if not address:
            return None
        at = file_offset(data,address)
        end = data.index(b'\0',at,min(at+256,len(data)))
        return data[at:end].decode('ascii')
    groups = {}
    for group in [0x1d,0x50,0x52,0x68]:
        address = table+group*12
        name,messages,count = words(address,3)
        if count>64:
            raise ValueError('Unexpected group count')
        entries=[]
        for index in range(count):
            msgname,flags,params=words(messages+index*12,3)
            entries.append(dict(id=hex(group*256+index),name=string(msgname),flags=hex(flags),params=hex(params)))
        groups[hex(group)]=dict(address=hex(address),name=string(name),message_table=hex(messages),count=count,entries=entries)
    assert groups['0x50']['name']=='Now Playing'
    assert groups['0x50']['entries'][0]['name']=='StartNowPlayingUpdates'
    assert groups['0x50']['entries'][0]['flags']=='0x1'
    assert groups['0x50']['entries'][1]['name']=='NowPlayingUpdate'
    assert groups['0x50']['entries'][1]['flags']=='0x2'
    assert groups['0x68']['name']=='Human Interface Device'
    assert words(table+0x52*12,3)==(0,0,0)
    reports={name:json.loads((BASE/name).read_text()) for name in ['hmi-rgi.json','hmi-bap-transport.json','hmi-pcore.json','hmi-trip-transport.json','hmi-bap-send.json','hmi-bap-controller.json']}
    assert all(not r['errors'] for r in reports.values())
    classes={c['name']:c for report in reports.values() for c in report['classes']}
    def cls(ending):
        hits=[c for name,c in classes.items() if name.endswith(ending)]
        assert len(hits)==1,ending
        return hits[0]
    connector=cls('/AppConnectorNavi')
    calls=[]
    for m in connector['methods']:
        if not m['name'].startswith('update'):
            continue
        rows=m['instructions']
        for i,row in enumerate(rows):
            target=row.get('constant',{})
            if target.get('name') in ['getBAPFunctionPropertyFSG','getBAPFunctionArrayFSG']:
                fct=rows[i-1].get('integer')
                if fct is not None:
                    calls.append(dict(method=m['name'],descriptor=m['descriptor'],rom_offset=m['offset'],lookup_pc=row['pc'],fct_id=fct,fct_hex=hex(fct),lookup=target['name']))
    expected={'updateRGStatus':17,'updateDistanceToNextManeuver':18,'updateCurrentPositionInfo':19,'updateTurnToInfo':20,'updateDistanceToDestination':21,'updateTimeToDestination':22,'updateManeuverDescriptor':23,'updateLaneGuidance':24,'updateActiveRGType':39,'updateExitView':49,'updateManeuverState':55}
    for name,fct in expected.items():
        assert any(c['method']==name and c['fct_id']==fct for c in calls),name
    downstream=[]
    for owner in ['/DSIBAPController','/BAPRequestHandlerImpl$1','/BAPRequestHandlerImpl$2','/BAPRequestHandlerImpl$3']:
        c=cls(owner)
        for m in c['methods']:
            targets=[dict(pc=i['pc'],**{k:i['constant'].get(k) for k in ['owner','name','descriptor']}) for i in m.get('instructions',[]) if i['operation'].startswith('invoke') and i.get('constant',{}).get('owner') in ['org/dsi/ifc/bap/DSIBAP','de/audi/app/bap/dsi/bap/IDSIBAPController']]
            if targets:downstream.append(dict(owner=c['name'],method=m['name'],rom_offset=m['offset'],calls=targets))
    porsche=cls('/FunctionListNaviPorsche')
    variant=next(m for m in porsche['methods'] if m['name']=='initVariantPorsche')
    capabilities=[]
    for i,row in enumerate(variant['instructions']):
        target=row.get('constant',{})
        if row['operation']=='putfield' and target.get('name','').endswith('Available'):
            assert variant['instructions'][i-1]['opcode']=='0x5a'
            previous=variant['instructions'][i-2]['integer']
            capabilities.append(dict(field=target['name'],pc=row['pc'],literal=previous))
    for field in ['fctManeuverDescriptorAvailable','fctDistanceToNextManeuverAvailable','fctLaneGuidanceAvailable','fctTurnToInfoAvailable']:
        assert any(c['field']==field and c['literal']==1 for c in capabilities)
    speed=[]
    for ending,method in [('/TrafficRegulationServicePorsche','updateCurrentTrafficSign'),('/PCoreNavigationTripDataProvider','updateSpeedLimit')]:
        c=cls(ending);m=next(m for m in c['methods'] if m['name']==method)
        speed.append(dict(owner=c['name'],method=method,descriptor=m['descriptor'],rom_offset=m['offset'],calls=[dict(pc=i['pc'],**{k:i['constant'].get(k) for k in ['owner','name','descriptor']}) for i in m['instructions'] if i['operation'].startswith('invoke') and 'constant' in i]))
    pinned=BASE/'upstream/edzenis/native/message_table.c'
    match=re.search(r'K2161_CTRL_MSG_TABLE_OFFSET\s*=\s*(0x[0-9a-fA-F]+)',pinned.read_text())
    assert match
    audi_table=int(match[1],16)
    interface=cls('/navi/CombiBAPServiceNavi')
    return dict(scope='static evidence only; no vehicle, listener, firmware write or SD change',driver=dict(path=str(DRIVER.relative_to(ROOT)),sha256=digest(DRIVER),exports={n:hex(exports[n]) for n in ['iap2_ctrl_msg_table','ident_info_funcs','iap2_msg','link_handle_iap2pkt','link_send_message','link_send_raw_message']},groups=groups,route_guidance_group_empty=True),audi_comparison=dict(repo='edzenis/mib2high-carplay-altscreen-rgi',commit=json.loads((BASE/'upstream/edzenis/tree.json').read_text())['sha'],k2161_table_address=hex(audi_table),mu1476_table_address=hex(table),offsets_match=audi_table==table,direct_hook_reuse_validated=False),jxe_sha256=reports['hmi-rgi.json']['jxe_sha256'],hmi_reports={n:digest(BASE/n) for n in reports},cluster_interface=dict(owner=interface['name'],methods=[m['name']+m['descriptor'] for m in interface['methods']]),bap_function_lookups=calls,bap_downstream_calls=downstream,porsche_advertised_capabilities=capabilities,speed_limit_static_call_chain=speed,open_questions=['Actual cluster support and presentation for this vehicle variant','Exact MU1476 sender ABI, callback ordering and receive observer seam','Complete active iap2.cfg filesystem extraction and message-direction configuration','No numeric iPhone speed-limit export established','Porsche cluster speed-limit input beyond navigation trip model is not established'])

if __name__=='__main__':
    result=audit();out=BASE/'feasibility.json';out.write_text(json.dumps(result,indent=2)+'\n')
    print(json.dumps(dict(driver_sha256=result['driver']['sha256'],rgi_group_empty=result['driver']['route_guidance_group_empty'],driver_offsets_match_audi=result['audi_comparison']['offsets_match'],bap_lookups=len(result['bap_function_lookups']),vehicle_verified=False,report=str(out.relative_to(ROOT))),indent=2))
