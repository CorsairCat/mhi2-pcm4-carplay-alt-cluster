#!/usr/bin/env python3
"""Private offline loader delta. Exact input guard, no vendor instructions edited."""
import argparse
import hashlib
from pathlib import Path
import struct
from compare_audi_interfaces import file_offset
# Stock dio_manager inputs: US K5186_1 / MU1476, and CN P1502 / MU1502, which
# differs from it only in the build date, host and changelist strings; ER
# K5126_1 / MU1394 (same RPATH form; its output e9c9429b is the dio_manager the
# EU wired v0.4.x cards ship).
EXPECTED={'0d81a2180cc684a2ae4e448523815f094e3550f65f3780827f7b84be65e31706',
          '68d4ba4758b0b94cbd1a8ddee5374d64fe87fdd6cf00f44ccb52891ea78083e9',
          '16ce48ead8d6d9f20fd725dd185348189759183881090fe575af3fc261d23eef',
          # JP POG24 P1102: both PT_LOAD segments match MU1394 exactly.
          '0ac586d6cd1c76d70d17b512feb8c40b1fad2d75f535a3c4f0707ed0688b18a2',
          # 0.7.5: MU0816 (MU0815 relinked; same RPATH form, output a044eb2e)
          # and MU1101 (MU1394 relinked; output c0e5d47a). The same edit on
          # the MU0815 stock (c5e2503c) gives its wired 6321ba7b.
          '10c4396eea535befebb3298802a7d039dd8ca75258db7465660eb6bcee1a49db',
          '17bde8987c03df05f2151f29c8457ea2bc612e9213070170ea069d5466363cd5',
          # 0.7.14: MU0818 (MU0815 code rebuilt; same RPATH form).
          '12acacae81881be7e8c55c50c5a32b5e06742e3888fc89ac2bf8318c91750775',
          # 0.7.20: MU1022 (MU1101 code relinked; same RPATH form).
          '5b2814bc5907983d1c1bd63eaad91d374646832bef5c2f205bbd3c4484031189',
          # 0.8.0: MU1302 (MU1101 code relinked; same RPATH form).
          'b8d5468a4d260e02ee92ec7ac7c4cb2c0a854264399a69073f0039e108813bc9'}
DEPENDENCY=b'/mnt/app/root/pcm4-projection/libpcm4-carplay.so'

def patch(source):
    if hashlib.sha256(source).hexdigest() not in EXPECTED:
        raise ValueError('Unsupported original dio_manager hash')
    b=bytearray(source)
    start=struct.unpack_from('<I',b,28)[0]
    size,count=struct.unpack_from('<HH',b,42)
    entries=[]
    for i in range(count):
        kind,offset,_,_,length=struct.unpack_from('<5I',b,start+i*size)
        if kind==2:
            for at in range(offset,offset+length,8):
                tag,value=struct.unpack_from('<II',b,at)
                entries.append((at,tag,value))
                if not tag:break
    strings=file_offset(b,next(v for _,t,v in entries if t==5))
    paths=[e for e in entries if e[1]==15]
    if len(paths)!=1:raise ValueError('Expected one RPATH')
    slot,_,index=paths[0];pos=strings+index
    end=b.index(0,pos);old=bytes(b[pos:end])
    if not old.startswith(b'/home/jenkins/') or len(DEPENDENCY)>len(old):
        raise ValueError('Expected unused Jenkins build RPATH space')
    # Replace the build-machine-only RPATH with an absolute dependency. Retain
    # all original NEEDED entries and their order; no search-path guess needed
    # for our library. Stock runtime still supplies its normal LD_LIBRARY_PATH.
    b[pos:end]=DEPENDENCY+bytes(len(old)-len(DEPENDENCY))
    struct.pack_into('<II',b,slot,1,index)
    assert len(b)==len(source)
    return bytes(b)

def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('source',type=Path);p.add_argument('output',type=Path)
    a=p.parse_args()
    if a.output.exists():raise SystemExit('Refusing existing output')
    result=patch(a.source.read_bytes());a.output.write_bytes(result)
    print(hashlib.sha256(result).hexdigest(),a.output)
if __name__=='__main__':main()
